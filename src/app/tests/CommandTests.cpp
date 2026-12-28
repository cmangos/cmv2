// SPDX-License-Identifier: MIT
// The program `cm` itself as a command line: against services played here, on their sockets in a data directory of the test, then
// against a whole server it started.
#define BOOST_TEST_MODULE cm_command
#include <boost/test/included/unit_test.hpp>

#include "centre/Database.h"

#include <cm/admin/ApiServer.h>
#include <cm/admin/Commands.h>
#include <cm/admin/Dispatcher.h>
#include <cm/admin/Services.h>
#include <cm/link/test/Ports.h>
#include <cm/log/Log.h>
#include <cm/paths/Paths.h>
#include <cm/supervise/Platform.h>
#include <cm/supervise/Process.h>
#include <cm/test/Lazy.h>
#include <cm/test/TempDir.h>

#include <boost/asio/io_context.hpp>
#include <boost/asio/local/stream_protocol.hpp>
#include <boost/asio/post.hpp>
#include <boost/json/parse.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <format>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace
{

namespace fs = std::filesystem;
namespace asio = boost::asio;
namespace json = boost::json;
namespace platform = cm::supervise::platform;
using namespace std::chrono_literals;
using cm::admin::Args;
using cm::admin::ArgSpec;
using cm::admin::ArgType;
using cm::admin::Caller;
using cm::admin::CommandSpec;
using cm::admin::Result;
using cm::admin::Service;
using Words = std::vector<std::string>;

// --- Services played here ---

constexpr std::array show_args{
    ArgSpec{.name = "name", .type = ArgType::text, .help = "character name", .required = true, .positional = true}};
constexpr std::array seal_args{
    ArgSpec{.name = "password", .type = ArgType::password, .help = "the vault's password", .required = true}};
constexpr std::array<CommandSpec, 3> store_own{{
    {"char.show", "show a character", show_args, false},
    {"char.list", "list the characters", {}, false},
    {"store.seal", "seal the vault", seal_args, true},
}};
constexpr auto store_table = cm::admin::with_generic_commands(store_own);
constexpr std::array kick_args{
    ArgSpec{.name = "channel", .type = ArgType::text, .help = "channel", .required = true, .positional = true},
    ArgSpec{.name = "name", .type = ArgType::text, .help = "character", .required = true, .positional = true},
    ArgSpec{.name = "reason", .type = ArgType::text, .help = "why"}};
constexpr std::array<CommandSpec, 1> social_own{{{"channel.kick", "kick a character out of a channel", kick_args, true}}};
constexpr auto social_table = cm::admin::with_generic_commands(social_own);

class FakeService
{
public:
    FakeService(Service service, fs::path const& data, std::span<const CommandSpec> table)
        : m_dispatcher(cm::admin::to_string(service), table)
    {
        std::string const name{cm::admin::to_string(service)};
        m_dispatcher.add("status", [name](Args const&, Caller const&) -> Result {
            return json::object{{"version", "fake"}, {"uptime", 5}, {"name", name}};
        });
        m_dispatcher.add("setting.list", [name](Args const&, Caller const&) -> Result {
            return json::object{{"settings", json::array{json::object{{"key", name + ".motd"}, {"value", "hi"}}}}};
        });
        auto const listening = m_server.listen(cm::admin::socket_path(data, service));
        BOOST_REQUIRE_MESSAGE(listening, (listening ? std::string{} : listening.error()));
    }
    FakeService(FakeService const&) = delete;
    FakeService& operator=(FakeService const&) = delete;
    ~FakeService()
    {
        asio::post(m_io, [this] { m_server.stop(); });
        if (m_thread.joinable())
            m_thread.join();
    }
    void add(std::string_view name, cm::admin::Dispatcher::Handler handler) { m_dispatcher.add(name, std::move(handler)); }
    void start()
    {
        m_thread = std::thread{[this] { m_io.run(); }};
    }

private:
    cm::admin::Dispatcher m_dispatcher;
    cm::log::Log m_log;
    asio::io_context m_io;
    cm::admin::ApiServer m_server{m_io, m_dispatcher, m_log};
    std::thread m_thread;
};

std::unique_ptr<FakeService> fake_store(fs::path const& data)
{
    auto store = std::make_unique<FakeService>(Service::store, data, store_table);
    store->add("char.show", [](Args const& args, Caller const&) -> Result {
        if (args.required_text("name") == "Nobody")
            return cm::unexpected(cm::admin::make_error(cm::admin::code::not_found, "no such character"));
        return json::object{{"name", args.required_text("name")}, {"level", 70}};
    });
    store->add("char.list", [](Args const&, Caller const&) -> Result {
        return json::object{{"characters", json::array{json::object{{"name", "Maria"}, {"level", 70}}, json::object{{"name", "Bob"}, {"level", 1}}}}};
    });
    store->add("store.seal", [](Args const& args, Caller const&) -> Result {
        return json::object{{"length", static_cast<std::int64_t>(args.required_text("password").size())}};
    });
    store->start();
    return store;
}

std::unique_ptr<FakeService> fake_social(fs::path const& data)
{
    auto social = std::make_unique<FakeService>(Service::social, data, social_table);
    social->add("channel.kick", [](Args const& args, Caller const&) -> Result {
        return json::object{{"kicked", args.required_text("name")}, {"reason", args.text("reason").value_or("-")}};
    });
    social->start();
    return social;
}

// Takes connections and never answers.
class FrozenService
{
public:
    FrozenService(Service service, fs::path const& data)
    {
        cm::admin::SocketName const name{cm::admin::socket_path(data, service)};
        BOOST_REQUIRE(name.ok());
        asio::local::stream_protocol::endpoint const endpoint{name.name()};
        m_acceptor.open(endpoint.protocol());
        m_acceptor.bind(endpoint);
        m_acceptor.listen(16);
    }

private:
    asio::io_context m_io;
    asio::local::stream_protocol::acceptor m_acceptor{m_io};
};

// --- The command line ---

std::string text_of(fs::path const& file)
{
    std::ifstream in{file};
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
}

bool eventually(std::function<bool()> const& condition, std::chrono::milliseconds timeout = 60s)
{
    auto const until = std::chrono::steady_clock::now() + timeout;
    while (!condition())
    {
        if (std::chrono::steady_clock::now() >= until)
            return false;
        std::this_thread::sleep_for(30ms);
    }
    return true;
}

// `cm <words...>`, running; ended with this object if it still runs.
class Running
{
public:
    Running(Words const& words, fs::path const& dir, std::string const& input = {})
    {
        static int count = 0;
        cm::supervise::LaunchSpec spec;
        spec.program = cm::paths::executable_dir() / "cm";
        spec.program += cm::paths::executable().extension();
        spec.arguments = words;
        spec.working_dir = dir;
        spec.input = input;
        spec.output = m_output = dir / std::format("out{}", ++count);
        auto const launched = cm::supervise::launch(spec);
        BOOST_REQUIRE_MESSAGE(launched, (launched ? std::string{} : launched.error()));
        m_process = *launched;
    }
    Running(Running const&) = delete;
    Running& operator=(Running const&) = delete;
    ~Running()
    {
        if (!ended())
            platform::kill_process(m_process.pid);
        (void)eventually([&] { return ended(); }, 5s);
    }
    bool ended()
    {
        if (!m_exit)
        {
            auto const check = platform::check_process(m_process.pid, m_process.tag);
            if (check.liveness != platform::Liveness::running)
                m_exit = check.exit_code.value_or(-1000);
        }
        return m_exit.has_value();
    }
    [[nodiscard]] int code() const { return m_exit.value_or(-1000); }
    [[nodiscard]] std::string shown() const { return text_of(m_output); } // stdout and stderr

private:
    fs::path m_output;
    cm::supervise::Launched m_process;
    std::optional<int> m_exit;
};

struct Ran
{
    int code = 0;
    std::string shown;

    [[nodiscard]] json::value data() const
    {
        boost::system::error_code error;
        auto const reply = json::parse(shown, error);
        BOOST_REQUIRE_MESSAGE(!error, shown);
        BOOST_REQUIRE_MESSAGE(reply.at("ok").as_bool(), shown);
        return reply.at("data");
    }
};

struct Server
{
    cm::test::TempDir dir{"cm_command"};
    fs::path data = dir / "data";

    Server() { fs::create_directories(data); }

    [[nodiscard]] Words with_data(Words words) const
    {
        words.insert(words.begin(), {"--data", cm::paths::to_utf8(data)});
        return words;
    }
    [[nodiscard]] Ran run(Words const& words, std::string const& input = {}) const
    {
        Running command{with_data(words), dir, input};
        BOOST_TEST_REQUIRE(eventually([&] { return command.ended(); }), cm::test::lazy([&] { return command.shown(); }));
        return {command.code(), command.shown()};
    }
    [[nodiscard]] std::string ok(Words const& words, std::string const& input = {}) const
    {
        auto const result = run(words, input);
        BOOST_REQUIRE_MESSAGE(result.code == 0, words.front() << ": code " << result.code << "\n" << result.shown);
        return result.shown;
    }
    // Refused with this code, and these words in its message.
    void refused(int code, Words const& words, std::string const& why) const
    {
        auto const result = run(words);
        BOOST_TEST(result.code == code, result.shown);
        BOOST_TEST(result.shown.contains(why), result.shown);
    }
};

} // namespace

BOOST_AUTO_TEST_CASE(each_command_goes_to_its_service)
{
    Server const server;
    auto const store = fake_store(server.data);
    auto const social = fake_social(server.data);

    BOOST_TEST(server.run({"char", "show", "Maria", "--json"}).data().at("name").as_string() == "Maria");
    BOOST_TEST(server.ok({"char", "list"}).contains("  name   level\n  Maria  70\n"));
    BOOST_TEST(server.run({"channel", "kick", "General", "Bob", "--reason", "spam", "--json"}).data().at("reason").as_string() == "spam");

    // The table is the service's, checked before anything is sent.
    server.refused(2, {"char", "show"}, "<name> is missing");
    server.refused(2, {"char", "show"}, "usage: cm char show <name>");
    server.refused(2, {"char", "frob"}, "unknown command 'char frob'");
    server.refused(2, {"char"}, "cm char show <name>");
    server.refused(1, {"char", "show", "Nobody"}, "no such character (not_found)");

    // A password goes from stdin to the service, never in the arguments.
    BOOST_TEST(server.run({"store", "seal", "--json"}, "s3cret\r\n").data().at("length").as_int64() == 6);
    server.refused(2, {"store", "seal"}, "no password on stdin");
    server.refused(2, {"store", "seal", "--password", "x"}, "never given as arguments");

    // One that does not run is named; the others answer.
    server.refused(3, {"account", "list"}, "login is not running");
    server.refused(3, {"account", "list"}, "login.sock");
    server.refused(3, {"stop"}, "supervisor is not running");
    server.refused(3, {"log", "follow", "all"}, "supervisor is not running");
}

BOOST_AUTO_TEST_CASE(what_every_service_has_is_named_with_service)
{
    Server const server;
    auto const store = fake_store(server.data);
    auto const social = fake_social(server.data);

    BOOST_TEST(server.ok({"setting", "list", "--service", "social"}).contains("social.motd"));
    BOOST_TEST(server.ok({"setting", "list", "--service=store"}).contains("store.motd"));
    BOOST_TEST(server.ok({"api", "ping", "--service", "store"}) == "store answers\n");
    BOOST_TEST(server.run({"api", "commands", "--service", "social", "--json"}).data().at("service").as_string() == "social");
    BOOST_TEST(server.run({"status", "--service", "store", "--json"}).data().at("name").as_string() == "store");
    server.refused(2, {"setting", "list"}, "which? --service supervisor|login|store|social");
    server.refused(2, {"char", "list", "--service", "social"}, "answered by store, not social");
    server.refused(2, {"api", "ping", "--service", "nowhere"}, "'nowhere'");
    // One without a handler for a generic command says so.
    server.refused(1, {"setting", "get", "x", "--service", "store"}, "unknown_command");
}

BOOST_AUTO_TEST_CASE(a_frozen_or_dead_service_does_not_hide_the_others)
{
    Server const server;
    server.refused(3, {"status"}, "the server is not running");
    auto const store = fake_store(server.data);
    FrozenService const social{Service::social, server.data};
    {
        FrozenService const dead{Service::login, server.data}; // leaves its file
    }
    auto const started = std::chrono::steady_clock::now();
    auto const services = server.run({"status", "--json"}).data().at("services");
    BOOST_TEST((std::chrono::steady_clock::now() - started < 20s)); // one time limit for all of them
    BOOST_TEST(services.at("store").at("state").as_string() == "running");
    BOOST_TEST(services.at("social").at("state").as_string() == "no_answer");
    BOOST_TEST(services.at("login").at("state").as_string() == "not_running");
    BOOST_TEST(services.at("login").at("detail").as_string().find("it stopped") != json::string::npos);
    BOOST_TEST(services.at("supervisor").at("detail").as_string().find("no socket") != json::string::npos);
    // A command to the frozen one fails instead of hanging.
    server.refused(3, {"channel", "kick", "a", "b"}, "no answer from social");
    server.refused(2, {"status", "now"}, "unexpected argument 'now'");
}

BOOST_AUTO_TEST_CASE(the_help_lists_what_runs_and_names_what_does_not)
{
    Server const server;
    auto const store = fake_store(server.data);
    auto const general = server.ok({"help"});
    BOOST_TEST(general.contains("char show"), general); // asked to the store
    BOOST_TEST(general.contains("login (not running"), general);
    BOOST_TEST(general.contains("  account "), general); // its domains
    BOOST_TEST(general.contains("setting list"), general);
    BOOST_TEST(server.ok({"--help"}) == general);
    BOOST_TEST(server.ok({"login", "--help"}) == general);
    BOOST_TEST(server.ok({"char", "help"}).contains("cm char show <name>"));
    BOOST_TEST(server.ok({"char", "show", "--help"}).starts_with("usage: cm char show <name>"));
    BOOST_TEST(server.ok({"account", "help"}).contains("Answered by login"));
    BOOST_TEST(server.ok({"setting", "help"}).contains("--service"));
    BOOST_TEST(server.ok({"status", "--help"}).contains("cm status --service <name>"));
    BOOST_TEST(server.ok({"log", "help"}).starts_with("usage: cm log level"));
    BOOST_TEST(server.ok({"help", "stop"}).starts_with("usage: cm stop"));
}

BOOST_AUTO_TEST_CASE(mistakes_about_the_logs_are_named)
{
    Server const server;
    for (auto const& [words, why] : std::vector<std::pair<Words, std::string>>{{{"log"}, "level, status or follow?"},
             {{"log", "burn"}, "log burn"}, {{"log", "level"}, "target is missing"}, {{"log", "level", "map", "info"}, "unknown target 'map'"},
             {{"log", "level", "store"}, "which level?"}, {{"log", "level", "store", "loud"}, "unknown level 'loud'"},
             {{"log", "level", "store", "info", "debug"}, "'debug'"}, {{"log", "level", "store", "info", "--for"}, "takes a duration"},
             {{"log", "level", "store", "info", "--for", "0"}, "at least 1 s"}, {{"log", "level", "store", "info", "--for=8d"}, "at most 7 days"},
             {{"log", "level", "store", "info", "--for", "5m", "--keep"}, "one of --for and --keep"}, {{"log", "status", "--keep"}, "'--keep'"},
             {{"log", "status", "store", "info"}, "'info'"}, {{"log", "status", "--service", "store"}, "without --service"},
             {{"log", "follow"}, "target is missing"}, {{"log", "follow", "all", "--level", "configured"}, "unknown level"},
             {{"log", "follow", "all", "--level"}, "takes a level"}, {{"log", "follow", "all", "now"}, "'now'"},
             {{"log", "follow", "all", "--json"}, "--json"}})
        server.refused(2, words, why);
    server.refused(3, {"log", "status"}, "supervisor.sock");
}

// The real thing: a server started by `cm`, looked at, given orders, followed, then stopped.
BOOST_AUTO_TEST_CASE(a_whole_server_from_its_start_to_its_stop)
{
    Server const server;
    {
        auto db = cm::centre::CentreDb::open(server.data, "test");
        BOOST_REQUIRE_MESSAGE(db, (db ? std::string{} : db.error()));
        for (auto const* key : {"directory.login_port", "directory.store_port", "directory.social_port"})
            BOOST_REQUIRE((*db)->settings().set((*db)->db(), key, std::to_string(cm::link::test::pick_port()), 0));
        BOOST_REQUIRE((*db)->children().set_listen_port(cm::link::test::pick_port()).has_value());
    }
    Running centre{server.with_data({}), server.dir};
    auto const screen = cm::test::lazy([&] { return centre.shown(); });
    auto const services = [&] {
        std::map<std::string, json::object> out;
        auto const list = server.run({"service", "list", "--json"});
        if (list.code == 0)
        {
            auto const data = list.data();
            for (auto const& one : data.at("services").as_array())
                out[std::string{one.at("service").as_string()}] = one.as_object();
        }
        return out;
    };
    auto const ready = [&] {
        auto const all = services();
        return all.size() == 3 && std::ranges::all_of(all, [](auto const& one) { return one.second.at("state").as_string() == "ready"; });
    };
    BOOST_TEST_REQUIRE(eventually(ready), screen);
    // Whatever fails below, nothing is left behind.
    struct Stop
    {
        Server const& server;
        ~Stop()
        {
            Running stop{server.with_data({"stop"}), server.dir};
            (void)eventually([&] { return stop.ended(); });
        }
    } const at_the_end{server};

    auto const status = server.ok({"status"});
    for (auto const* line : {"supervisor  running, cm ", "login       running, cm ", "store       running, cm ", "social      running, cm "})
        BOOST_TEST(status.contains(line), status);
    BOOST_TEST(server.ok({"service", "list"}).starts_with("service  state"));
    BOOST_TEST(server.ok({"help"}).contains("service restart"));

    Running follow{server.with_data({"log", "follow", "all", "--level", "debug"}), server.dir};
    auto const followed = cm::test::lazy([&] { return follow.shown(); });
    for (auto const* name : {"supervisor  -- followed", "login       -- followed", "store       -- followed", "social      -- followed"})
        BOOST_TEST_REQUIRE(eventually([&] { return follow.shown().contains(name); }), followed);

    // Held, then back.
    BOOST_TEST(server.ok({"service", "stop", "social"}).contains("under way"));
    BOOST_TEST_REQUIRE(eventually([&] { return services().at("social").at("pid").as_int64() == 0; }), screen);
    auto const held = server.ok({"status"});
    BOOST_TEST(held.contains("held stopped: cm service start social"), held);
    BOOST_TEST(server.ok({"service", "stop", "social"}).contains("nothing to do"));
    (void)server.ok({"service", "start", "social"});
    BOOST_TEST_REQUIRE(eventually(ready), screen);
    BOOST_TEST_REQUIRE(eventually([&] { return follow.shown().contains("social      -- followed again"); }), followed);
    server.refused(1, {"service", "stop", "store"}, "never stopped alone");

    auto const levels = server.ok({"log", "level", "store", "debug", "--for", "5m"});
    BOOST_TEST(levels.contains("store       info        debug       "), levels);
    BOOST_TEST(levels.contains(" left\n"), levels);
    BOOST_TEST(server.ok({"log", "level", "store", "detail", "--keep"}).contains("kept"));
    BOOST_TEST(server.ok({"log", "level", "store", "configured"}).contains("store       info        info        -"));
    auto const all = server.ok({"log", "status"});
    BOOST_TEST(std::ranges::count(all, '\n') == 5, all);

    (void)server.ok({"setting", "set", "restart.delay_max_ms", "1500", "--service", "supervisor"});
    BOOST_TEST(server.ok({"setting", "get", "restart.delay_max_ms", "--service", "supervisor"}).contains("1500"));

    // Its new database: a file, without a word about a password; a server's password is asked, and never shown.
    (void)server.ok({"service", "database", "login", "elsewhere.db"});
    BOOST_TEST(server.ok({"service", "storage"}).contains("elsewhere.db"));
    auto const placed = server.ok({"service", "database", "login", "mysql://someone@localhost:3306/cm", "--password"}, "s3cret\n");
    BOOST_TEST(placed.contains("mysql://someone"), placed);
    BOOST_TEST(!placed.contains("s3cret"), placed);
    BOOST_TEST(!server.ok({"service", "storage"}).contains("s3cret"));

    std::vector<std::int64_t> pids;
    for (auto const& [name, one] : services())
        pids.push_back(one.at("pid").as_int64());
    auto const stopped = server.ok({"stop"});
    BOOST_TEST(stopped.ends_with("stopped\n"), stopped);
    BOOST_TEST(centre.ended()); // when `cm stop` returns, not a moment later
    BOOST_TEST(centre.code() == 0, screen);
    for (auto const pid : pids)
        BOOST_TEST(!platform::process_tag(static_cast<platform::Pid>(pid)).has_value());
    BOOST_TEST_REQUIRE(eventually([&] { return follow.ended(); }), followed);
    BOOST_TEST(follow.code() == 1);
    BOOST_TEST(follow.shown().contains("cm: the supervisor "), followed);
    server.refused(3, {"status"}, "the server is not running");
}
