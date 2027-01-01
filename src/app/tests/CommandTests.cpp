// SPDX-License-Identifier: MIT
// The program `cm` itself as a command line: against services played here, on their sockets in a data directory of the test, then
// against a whole server it started.
#define BOOST_TEST_MODULE cm_command
#include <boost/test/included/unit_test.hpp>

#include <cm/test/Parts.h>

#include "centre/Database.h"
#include "login/db/Database.h"
#include "login/db/Settings.h"
#include "gamedata/tests/DataFixture.h"
#include "login/server/tests/Wire.h"
#include "relay/Relay.h"
#include "relay/tests/Player.h"
#include "vault/db/Characters.h"
#include "vault/db/Database.h"
#include "web/db/Database.h"
#include "web/server/testing/PageClient.h"

#include <cm/admin/ApiServer.h>
#include <cm/admin/Commands.h>
#include <cm/admin/Dispatcher.h>
#include <cm/admin/Services.h>
#include <cm/crypto/Random.h>
#include <cm/crypto/Srp6.h>
#include <cm/link/test/Ports.h>
#include <cm/log/Log.h>
#include <cm/paths/Paths.h>
#include <cm/store/Database.h>
#include <cm/store/Units.h>
#include <cm/supervise/Platform.h>
#include <cm/supervise/Process.h>
#include <cm/test/Lazy.h>
#include <cm/test/Server.h>
#include <cm/test/TempDir.h>

#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/local/stream_protocol.hpp>
#include <boost/asio/post.hpp>
#include <boost/json/parse.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <format>
#include <fstream>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <thread>
#include <tuple>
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
constexpr std::array erase_args{
    ArgSpec{.name = "number", .type = ArgType::integer, .help = "its number", .required = true, .positional = true}, cm::admin::confirmation};
constexpr std::array<CommandSpec, 4> store_own{{
    {"char.erase", "erase a character for good", erase_args, true},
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
    store->add("char.erase", [](Args const& args, Caller const&) -> Result {
        return json::object{{"erased", args.required_boolean("yes") ? args.required_integer("number") : 0}};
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
    std::uint16_t web_port = cm::link::test::pick_port(); // written by choose_ports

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

// Its ports, free ones; the one of the game clients is returned.
std::uint16_t choose_ports(Server const& server)
{
    auto db = cm::centre::CentreDb::open(server.data, "test");
    BOOST_REQUIRE_MESSAGE(db, (db ? std::string{} : db.error()));
    for (auto const* key : {"directory.login_port", "directory.store_port", "directory.social_port"})
        BOOST_REQUIRE((*db)->settings().set((*db)->db(), key, std::to_string(cm::link::test::pick_port()), 0));
    BOOST_REQUIRE((*db)->children().set_listen_port(cm::link::test::pick_port()).has_value());

    auto const port = cm::link::test::pick_port();
    auto login = cm::login::db::open_database(server.data / "login.db", "test", 0);
    BOOST_REQUIRE(login.has_value());
    auto settings = cm::login::db::load_settings(login->db);
    BOOST_REQUIRE(settings.has_value());
    BOOST_REQUIRE(settings->set(login->db, cm::login::setting::login_port.key, std::to_string(port), 0));
    BOOST_REQUIRE(settings->set(login->db, cm::login::setting::login_address.key, "127.0.0.1", 0));
    BOOST_REQUIRE(settings->set(login->db, cm::login::setting::game_address.key, "127.0.0.1", 0));
    BOOST_REQUIRE(settings->set(login->db, cm::login::setting::game_port.key, std::to_string(cm::link::test::pick_port()), 0));

    auto web = cm::web::open_database(server.data / "web.db", "test", 0);
    BOOST_REQUIRE(web.has_value());
    auto of_web = cm::store::Settings::load(web->db, cm::web::setting::all);
    BOOST_REQUIRE(of_web.has_value());
    BOOST_REQUIRE(of_web->set(web->db, cm::web::setting::port.key, std::to_string(server.web_port), 0));
    return port;
}

// Stops it with `cm stop`, whatever fails before: nothing is left behind.
struct StopAtTheEnd
{
    Server const& server;

    explicit StopAtTheEnd(Server const& started) : server(started) {}
    StopAtTheEnd(StopAtTheEnd const&) = delete;
    StopAtTheEnd& operator=(StopAtTheEnd const&) = delete;
    ~StopAtTheEnd()
    {
        Running stop{server.with_data({"stop"}), server.dir};
        (void)eventually([&] { return stop.ended(); });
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

    // A password goes from stdin to the service, or is given.
    BOOST_TEST(server.run({"store", "seal", "--json"}, "s3cret\r\n").data().at("length").as_int64() == 6);
    server.refused(2, {"store", "seal"}, "no password on stdin");
    BOOST_TEST(server.run({"store", "seal", "--password", "hush", "--json"}).data().at("length").as_int64() == 4);

    // What cannot be undone is asked for; there is nobody to ask here.
    server.refused(2, {"char", "erase", "12"}, "this cannot be undone: add --yes");
    BOOST_TEST(server.run({"char", "erase", "12", "--yes", "--json"}).data().at("erased").as_int64() == 12);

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
    server.refused(2, {"setting", "list"}, "which? --service supervisor|login|store|social|web");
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
             {{"log", "burn"}, "log burn"}, {{"log", "level"}, "target is missing"}, {{"log", "level", "node", "info"}, "unknown target 'node'"},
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
    (void)choose_ports(server);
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
        return all.size() == 6 && std::ranges::all_of(all, [](auto const& one) { return one.second.at("state").as_string() == "ready"; });
    };
    BOOST_TEST_REQUIRE(eventually(ready), screen);
    StopAtTheEnd const at_the_end{server};

    auto const status = server.ok({"status"});
    for (auto const* line : {"supervisor  running, cm ", "login       running, cm ", "store       running, cm ", "social      running, cm ", "web         running, cm ", "relay       running, cm ", "map         running, cm "})
        BOOST_TEST(status.contains(line), status);
    BOOST_TEST(server.ok({"service", "list"}).starts_with("service  state"));
    BOOST_TEST(server.ok({"help"}).contains("service restart"));

    Running follow{server.with_data({"log", "follow", "all", "--level", "debug"}), server.dir};
    auto const followed = cm::test::lazy([&] { return follow.shown(); });
    for (auto const* name : {"supervisor  -- followed", "login       -- followed", "store       -- followed", "social      -- followed", "web         -- followed", "relay       -- followed", "map         -- followed"})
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
    BOOST_TEST(std::ranges::count(all, '\n') == 8, all);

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

// A new server and an account, nothing else: each client gets in and finds a realm of its version, open. They are made once only.
BOOST_AUTO_TEST_CASE(players_log_in_on_a_new_server)
{
    namespace login = cm::login;
    Server const server;
    auto const port = choose_ports(server);
    Running centre{server.with_data({}), server.dir};
    auto const screen = cm::test::lazy([&] { return centre.shown(); });
    StopAtTheEnd const at_the_end{server};
    BOOST_TEST_REQUIRE(eventually([&] { return server.run({"account", "list"}).code == 0; }), screen);

    (void)server.ok({"account", "create", "Player"}, "s3cret\n");
    BOOST_TEST(fs::exists(server.data / "store.db")); // made by itself
    server.refused(2, {"char", "show"}, "<character> is missing");
    BOOST_TEST_REQUIRE(eventually([&] { return server.ok({"realm", "list"}).contains("CM WoTLK"); }), screen);
    server.refused(2, {"account", "create", "Other"}, "no password on stdin");
    struct Game
    {
        std::uint16_t build;
        std::string expansion;
        std::string realm;
    };
    std::array<Game, 3> const games{{{5875, "classic", "CM Vanilla"}, {8606, "tbc", "CM TBC"}, {12340, "wotlk", "CM WoTLK"}}};
    BOOST_TEST(eventually([&] {
        auto const all = server.run({"status", "--service", "login", "--json"}).data().at("realms").as_array();
        return all.size() == games.size() && std::ranges::all_of(all, [](json::value const& one) { return one.at("online").as_bool(); });
    }), screen);

    for (auto const& game : games)
        BOOST_TEST_CONTEXT("build " << game.build)
        {
            {
                login::test::Wire wire{port};
                login::test::TestClient client{game.build, "player", "wrong", 1};
                BOOST_TEST((login::test::tcp_login(wire, client).answer() == login::AuthResult::unknown_account));
            }
            login::test::Wire wire{port};
            login::test::TestClient client{game.build, "player", "s3cret", 2};
            BOOST_TEST_REQUIRE(login::test::tcp_login(wire, client).in(client), screen);
            auto const list = login::test::realm_list(wire, client);
            BOOST_REQUIRE(list.has_value());
            BOOST_TEST_REQUIRE(list->realms.size() == 1U); // those of the other versions are not for this client
            BOOST_TEST(list->realms.front().name == game.realm);
            BOOST_TEST((list->realms.front().flags & login::realm_flag::offline) == 0);
        }

    BOOST_TEST(eventually([&] { return server.run({"status", "--service", "login", "--json"}).data().at("clients").at("counters").at("logins").as_int64() == 3; }));
    (void)server.ok({"ban", "account", "player", "permanent", "test"});
    login::test::Wire wire{port};
    login::test::TestClient client{12340, "player", "s3cret", 3};
    BOOST_TEST(!login::test::tcp_login(wire, client).in(client));
    BOOST_TEST(!centre.shown().contains("s3cret"));

    // Deleted, they do not come back with the next start.
    for (auto const& game : games)
        (void)server.ok({"realm", "delete", game.realm});
    auto const connected = [&] { return server.run({"status", "--service", "login", "--json"}); };
    auto const before = connected().data().at("pid").as_int64();
    (void)server.ok({"service", "restart", "login"});
    BOOST_TEST_REQUIRE(eventually([&] {
        auto const now = connected();
        return now.code == 0 && now.data().at("pid").as_int64() != before && now.data().at("store").as_string() == "connected";
    }), screen);
    auto const left = server.ok({"realm", "list"});
    BOOST_TEST(!left.contains("CM "), left);
    BOOST_TEST(server.ok({"stop"}).ends_with("stopped\n"));
}

namespace
{

// A client.db with one kind of character: a human warrior.
void add_client_data(fs::path const& to)
{
    cm::gamedata::test::Data const data;
    for (auto const version : cm::gamedata::test::versions)
    {
        std::int64_t const ours = version == cm::link::Expansion::wotlk ? 17 : 0;
        data.add("dbc_chr_races", version, {{{"ID", 1}, {"Flags", 12}}});
        data.add("dbc_chr_classes", version, {{{"ID", 1}}});
        data.add("dbc_char_base_info", version, {{{"ID", 0}, {"RaceID", 1}, {"ClassID", 1}}});
        std::vector<cm::gamedata::test::Values> sections;
        for (std::int64_t const part : {0, 1, 3})
            for (std::int64_t color = 0; color < 3; ++color)
                sections.push_back({{"ID", std::ssize(sections) + 1}, {"RaceID", 1}, {"SexID", 0}, {"BaseSection", part}, {"VariationIndex", 0}, {"ColorIndex", color}, {"Flags", ours}});
        data.add("dbc_char_sections", version, sections);
        data.add("dbc_character_facial_hair_styles", version, {{{"ID", 0}, {"RaceID", 1}, {"SexID", 0}, {"VariationID", 0}}});
    }
    fs::copy(data.root(), to, fs::copy_options::recursive);
}

} // namespace

// The three games on a new server, with the real programs, each of which is killed while characters are made. Without the client's
// data first: everything works but that, and what to type is said.
namespace
{

void services_die_while_characters_are_made(cm::link::Expansion version)
{
    using cm::link::Expansion;
    using cm::relay::test::Player;
    using cm::client::Opcode;
    using cm::client::ResponseCode;
    Server const server;
    auto const port = choose_ports(server);
    Running centre{server.with_data({}), server.dir};
    auto const screen = cm::test::lazy([&] { return centre.shown(); });
    StopAtTheEnd const at_the_end{server};
    auto const login = [&] { return server.run({"status", "--service", "login", "--json"}); };
    auto const open_realms = [&] {
        auto const now = login();
        if (now.code != 0 || !now.data().as_object().contains("realms"))
            return std::ptrdiff_t{0};
        return std::ranges::count_if(now.data().at("realms").as_array(), [](json::value const& one) { return one.at("online").as_bool(); });
    };
    BOOST_TEST_REQUIRE(eventually([&] { return open_realms() == 3; }), screen);
    auto const address = std::string{login().data().at("realms").at(0).at("address").as_string()};
    auto const game_port = static_cast<std::uint16_t>(std::stoi(address.substr(address.rfind(':') + 1)));
    auto const make = [](Player& player, std::string const& name) {
        auto wanted = cm::relay::test::maria(name);
        player.send(Opcode::CMSG_CHAR_CREATE, cm::client::write(wanted));
    };
    auto const enter = [&](Expansion its) {
        std::optional<Player> out;
        BOOST_TEST_REQUIRE(eventually([&] {
            out.emplace(its, "player" + std::to_string(static_cast<int>(its)), port, game_port);
            return out->logged_in() && out->enter().code == ResponseCode::AUTH_OK;
        }), screen);
        return std::move(*out);
    };
    for (auto const each : cm::relay::test::versions)
        (void)server.ok({"account", "create", "player" + std::to_string(static_cast<int>(each))}, "PLAYER" + std::to_string(static_cast<int>(each)) + "\n");

    {
        BOOST_TEST_REQUIRE(eventually([&] { return server.ok({"status"}).contains("No character can be created on the realms of wotlk: "); }), screen);
        auto const status = server.ok({"status"});
        for (auto const* const game : {"classic", "tbc", "wotlk"})
            BOOST_TEST(status.contains("No character can be created on the realms of " + std::string{game}), status);
        BOOST_TEST(status.contains("cm_extract --client "), status);
        BOOST_TEST(eventually([&] { return centre.shown().contains("no character can be created on the realms of wotlk: "); }), screen);
        auto player = enter(Expansion::wotlk);
        BOOST_TEST(player.list().value().empty());
        BOOST_TEST((player.create(cm::relay::test::maria()) == ResponseCode::CHAR_CREATE_DISABLED));
    }
    // Made while the server runs: taken by itself.
    add_client_data(server.data / "client");
    BOOST_TEST_REQUIRE(eventually([&] { return !server.ok({"status"}).contains("No character can be created"); }), screen);

    std::vector<std::string> victims{"store", "relay", "login"};
    if (version == Expansion::wotlk) // the third fall of the store in ten minutes: the server waits for an administrator
        victims.insert(victims.end(), {"store", "store"});
    int falls = 0;
    int round = 3 * static_cast<int>(version);
    for (auto const& victim : victims)
    {
        int const wait_ms = 3 * static_cast<int>(version);
        auto const realm = std::to_string(static_cast<int>(version) + 1);
        std::string const name = std::string{"Za"} + static_cast<char>('a' + round++);
        BOOST_TEST_CONTEXT(victim << " killed " << wait_ms << " ms after " << name << " was asked for, in " << cm::link::to_string(version))
        {
            auto player = enter(version);
            auto const pid = [&] {
                auto const now = server.run({"status", "--service", victim, "--json"});
                return now.code == 0 ? now.data().at("pid").as_int64() : 0;
            };
            auto const before = pid();
            BOOST_TEST_REQUIRE(before != 0);
            auto const asked = std::chrono::steady_clock::now();
            make(player, name);
            std::this_thread::sleep_for(std::chrono::milliseconds{wait_ms});
            platform::kill_process(static_cast<platform::Pid>(before));
            if (victim == "store" && ++falls % 3 == 0)
                BOOST_TEST_REQUIRE(eventually([&] { return server.run({"service", "resume"}).code == 0; }), screen);
            auto const answer = player.wait_for(Opcode::SMSG_CHAR_CREATE);
            // On a slow machine, a store that an administrator brings back comes too late: a failure is said then, and the list tells.
            bool const in_time = std::chrono::steady_clock::now() - asked < cm::relay::RelayTimes{}.screen;
            BOOST_TEST_REQUIRE(eventually([&] { return pid() != 0 && pid() != before && open_realms() == 3; }), screen);
            auto const count = [&] {
                auto const all = server.run({"char", "list", name, "--realm", realm, "--json"});
                return all.code == 0 ? std::ssize(all.data().at("characters").as_array()) : -1;
            };
            BOOST_TEST_REQUIRE(eventually([&] { return count() >= 0; }), screen);
            if (victim == "relay")
                BOOST_TEST(count() <= 1);
            else // nobody was sent away, and it was made
            {
                BOOST_REQUIRE(answer.has_value());
                cm::client::VersionOf const scope{version};
                bool const made = cm::client::read_char_result(*answer).value() == ResponseCode::CHAR_CREATE_SUCCESS;
                BOOST_TEST((made || !in_time), screen);
                BOOST_TEST((count() == 1 || (!made && count() == 0)));
                BOOST_TEST(player.list().value().size() <= 10U);
            }
            // Its player sees the truth, and its name serves once more.
            auto again = enter(version);
            auto const seen = again.list().value();
            BOOST_TEST(std::ranges::count(seen, name, &cm::client::CharEnumEntry::name) == count());
            if (count() == 1)
                BOOST_TEST((again.remove(std::ranges::find(seen, name, &cm::client::CharEnumEntry::name)->guid) == ResponseCode::CHAR_DELETE_SUCCESS));
            BOOST_TEST((again.create(cm::relay::test::maria(name)) == ResponseCode::CHAR_CREATE_SUCCESS));
            BOOST_TEST((again.remove(again.list().value().back().guid) == ResponseCode::CHAR_DELETE_SUCCESS));
        }
    }
}

} // namespace

// Each at the same time as the others (cm/test/Parts.h), on a server of its own, where all of them fall one after the other.
BOOST_AUTO_TEST_CASE(services_that_die_cost_no_character_and_make_none_twice_1_12_1) { services_die_while_characters_are_made(cm::link::Expansion::classic); }
BOOST_AUTO_TEST_CASE(services_that_die_cost_no_character_and_make_none_twice_2_4_3) { services_die_while_characters_are_made(cm::link::Expansion::tbc); }
BOOST_AUTO_TEST_CASE(services_that_die_cost_no_character_and_make_none_twice_3_3_5a) { services_die_while_characters_are_made(cm::link::Expansion::wotlk); }

// The trash is emptied while the services are killed, at another moment each time. An account never goes before its characters, all of
// them go in the end, and what somebody else had sent them comes back to him once.
BOOST_AUTO_TEST_CASE(accounts_are_erased_whatever_falls)
{
    namespace vault = cm::vault;
    namespace store = cm::store;
    constexpr int each_round = 5;
    constexpr int characters = 6; // of each account, on each of two realms
    auto const* const given = std::getenv("CM_ERASE_ROUNDS");
    int const rounds = given != nullptr ? std::atoi(given) : 6;
    // The realm with a database of its own has it in a file, or on the server of CM_TEST_ENGINE ("mysql", "postgresql").
    auto const* const engine = std::getenv("CM_TEST_ENGINE");
    std::optional<cm::test::ServerDatabase> on_server;
    if (engine != nullptr && std::string_view{engine} != "sqlite")
        on_server.emplace(std::string_view{engine} == "mysql" ? store::Engine::mysql : store::Engine::postgresql);
    Server const server;
    (void)choose_ports(server);
    auto const place_of = [&](std::string const& file) {
        return on_server && file == "beside.db" ? store::Place{on_server->options()} : store::Place{server.data / file};
    };
    auto const open_there = [&](std::string const& file) {
        auto const place = place_of(file);
        auto const* const path = std::get_if<fs::path>(&place);
        auto db = path != nullptr ? store::Database::open(*path, {.create = false}) : store::Database::connect(std::get<store::ServerOptions>(place));
        BOOST_REQUIRE_MESSAGE(db, (db ? std::string{} : store::describe(db.error())));
        return std::move(*db);
    };
    auto const count = [&](std::string const& file, std::string const& sql) {
        auto db = open_there(file);
        auto const found = db.scalar_int64(sql);
        BOOST_REQUIRE_MESSAGE(found, (found ? std::string{} : store::describe(found.error())));
        return found->value_or(-1);
    };
    {
        Running centre{server.with_data({}), server.dir};
        StopAtTheEnd const at_the_end{server};
        BOOST_TEST_REQUIRE(eventually([&] { return server.run({"status", "--service", "login", "--json"}).code == 0; }));
        BOOST_TEST_REQUIRE(eventually([&] { return server.run({"realm", "create", "Beside", "--id", "7", "--database", on_server ? on_server->url() : "beside.db"}).code == 0; }));
    }
    int const accounts = rounds * each_round;
    {
        auto login = cm::login::db::open_database(server.data / "login.db", "test", 0);
        BOOST_REQUIRE(login.has_value());
        cm::crypto::SeededRandom random{5};
        auto const made = login->db.transaction([&]() -> cm::expected<void, store::Error> {
            for (int account = 1; account <= accounts + 1; ++account)
            {
                std::string const name = std::format("P{}", account);
                auto const credentials = cm::crypto::srp6::make_credentials(name, name, random).value();
                auto const done = login->db.exec("INSERT INTO account (account_id, username, salt, verifier, created_at) VALUES (?, ?, ?, ?, 0)", account, name,
                    credentials.salt, credentials.verifier);
                if (!done)
                    return cm::unexpected(done.error());
            }
            return {};
        });
        BOOST_REQUIRE(made.has_value());
    }
    auto const letters = [](std::int64_t n) {
        std::string out;
        for (int i = 0; i < 4; ++i, n /= 26)
            out += static_cast<char>('a' + n % 26);
        return out;
    };
    for (auto const& [file, realm] : std::array<std::pair<std::string, int>, 2>{{{"store.db", 1}, {"beside.db", 7}}})
    {
        auto opened = vault::open_database(place_of(file), "test", 1);
        BOOST_REQUIRE(opened.has_value());
        auto& db = opened->db;
        auto const made = db.transaction([&]() -> cm::expected<void, store::Error> {
            auto const one = [&](int account, std::string const& name) {
                vault::Character wanted;
                wanted.realm = realm;
                wanted.account = account;
                wanted.name = name;
                return vault::create_character(db, wanted, {}, 1).value().id;
            };
            auto const keeper = one(accounts + 1, "Keeper");
            std::int64_t n = 1000;
            for (int account = 1; account <= accounts; ++account)
                for (int i = 0; i < characters; ++i)
                {
                    auto const who = one(account, "Z" + letters(account * characters + i));
                    ++n; // to be paid for: still the keeper's
                    for (auto const& done : {db.exec("INSERT INTO item_holder (holder_kind, holder_id, realm_id) VALUES (2, ?, ?)", n, realm),
                             db.exec("INSERT INTO mail (mail_id, realm_id, receiver_id, sender_kind, sender_character_id, cod, deliver_at, expire_at) VALUES "
                                     "(?, ?, ?, 0, ?, 5, 1, 4000000000)",
                                 n, realm, who, keeper),
                             db.exec("INSERT INTO item (holder_kind, holder_id, realm_id, container, slot, item_id, entry, stack_count) VALUES (2, ?, ?, 0, 0, ?, 25, 1)",
                                 n, realm, n)})
                        if (!done)
                            return cm::unexpected(done.error());
                }
            return {};
        });
        BOOST_REQUIRE_MESSAGE(made, (made ? std::string{} : store::describe(made.error())));
    }

    Running centre{server.with_data({}), server.dir};
    auto const screen = cm::test::lazy([&] { return centre.shown(); });
    StopAtTheEnd const at_the_end{server};
    auto const pid = [&](std::string const& service) {
        auto const now = server.run({"status", "--service", service, "--json"});
        return now.code == 0 ? now.data().at("pid").as_int64() : 0;
    };
    // The accounts first: one that is not there any more has no character left anywhere.
    auto const none_before_its_characters = [&] {
        std::vector<std::int64_t> there;
        {
            auto db = store::Database::open(server.data / "login.db", {.create = false});
            BOOST_REQUIRE(store::each_row(db->query("SELECT account_id FROM account"), [&](store::Statement const& row) { there.push_back(row.int64(0)); }).has_value());
        }
        for (auto const* const file : {"store.db", "beside.db"})
        {
            auto db = open_there(file);
            BOOST_REQUIRE(store::each_row(db.query("SELECT DISTINCT account_id FROM character_identity"), [&](store::Statement const& row) {
                BOOST_TEST(std::ranges::contains(there, row.int64(0)), "account " << row.int64(0) << " is gone, not its characters in " << file);
            }).has_value());
        }
    };
    BOOST_TEST_REQUIRE(eventually([&] { return pid("login") != 0 && pid("store") != 0; }), screen);
    for (int round = 0; round < rounds; ++round)
    {
        std::string const victim = round % 3 == 2 ? "store" : "login";
        int const wait_ms = 1 + (round * 7) % 60;
        BOOST_TEST_CONTEXT(victim << " killed " << wait_ms << " ms later, round " << round)
        {
            for (int i = 1; i <= each_round; ++i)
                BOOST_TEST_REQUIRE(eventually([&] { return server.run({"account", "delete", std::format("P{}", round * each_round + i)}).code == 0; }), screen);
            auto const before = pid(victim);
            BOOST_TEST_REQUIRE(before != 0);
            BOOST_TEST_REQUIRE(server.run({"account", "empty_trash", "--count", std::to_string(each_round), "--yes"}).code == 0, screen);
            std::this_thread::sleep_for(std::chrono::milliseconds{wait_ms});
            platform::kill_process(static_cast<platform::Pid>(before));
            none_before_its_characters();
            auto const left = count("login.db", "SELECT count(*) FROM account WHERE is_erasing = 1");
            auto const played = count("beside.db", "SELECT count(*) FROM character_identity") - 1 - (rounds - round - 1) * each_round * characters;
            BOOST_TEST_MESSAGE(std::format("{} fell after {} ms: {} accounts and {} characters were left", victim, wait_ms, left, played));
            BOOST_TEST_REQUIRE(eventually([&] {
                if (given != nullptr)
                    (void)server.run({"service", "resume"}); // more falls than a supervisor takes
                auto const now = pid(victim);
                return now != 0 && now != before;
            }), screen);
            BOOST_TEST_REQUIRE(eventually([&] {
                none_before_its_characters();
                return count("login.db", "SELECT count(*) FROM account") == accounts + 1 - (round + 1) * each_round;
            }), screen);
            none_before_its_characters();
        }
    }
    for (auto const* const file : {"store.db", "beside.db"})
    {
        BOOST_TEST(count(file, "SELECT count(*) FROM character_identity") == 1); // the keeper
        BOOST_TEST(count(file, "SELECT count(*) FROM mail m JOIN character_identity i ON i.character_id = m.receiver_id WHERE m.is_returned = 1 AND m.cod = 0") ==
            accounts * characters);
        BOOST_TEST(count(file, "SELECT count(*) FROM item") == accounts * characters);
        BOOST_TEST(count(file, "SELECT count(*) FROM item_holder") == accounts * characters + 1);
    }
}

// Players walk, talk to the server and leave, and each program is killed meanwhile, at another moment each time. What was sent and
// heard comes back or not, by what fell; never a place where nobody was, never one before the last that was written, never a
// character in two places, and everyone plays again.
namespace
{

void services_die_while_they_play(cm::link::Expansion version)
{
    using cm::link::Expansion;
    using cm::relay::test::Player;
    using cm::client::Opcode;
    using cm::client::ResponseCode;
    Server const server;
    auto const port = choose_ports(server);
    add_client_data(server.data / "client");
    Running centre{server.with_data({}), server.dir};
    auto const screen = cm::test::lazy([&] { return centre.shown(); });
    StopAtTheEnd const at_the_end{server};
    auto const status_of = [&](std::string const& service) -> json::object {
        auto const now = server.run({"status", "--service", service, "--json"});
        return now.code == 0 ? now.data().as_object() : json::object{};
    };
    // Each realm can be reached, and its world entered.
    auto const open = [&] {
        auto const now = status_of("login");
        return now.contains("realms") && now.at("realms").as_array().size() == 3 && std::ranges::all_of(now.at("realms").as_array(), [](json::value const& one) {
            return one.at("online").as_bool() && one.as_object().contains("in_world");
        });
    };
    BOOST_TEST_REQUIRE(eventually(open), screen);
    BOOST_TEST_REQUIRE(eventually([&] { return !server.ok({"status"}).contains("No character can be created"); }), screen);
    auto const address = std::string{status_of("login").at("realms").at(0).at("address").as_string()};
    auto const game_port = static_cast<std::uint16_t>(std::stoi(address.substr(address.rfind(':') + 1)));
    auto const enter = [&](Expansion its) {
        std::optional<Player> out;
        BOOST_TEST_REQUIRE(eventually([&] {
            out.emplace(its, "player" + std::to_string(static_cast<int>(its)), port, game_port);
            return out->logged_in() && out->enter().code == ResponseCode::AUTH_OK;
        }), screen);
        return std::move(*out);
    };
    auto const kept = [&](Expansion its) { // where the store has it
        json::object out;
        BOOST_TEST_REQUIRE(eventually([&] {
            auto const shown = server.run({"char", "show", "Maria", "--realm", std::to_string(static_cast<int>(its) + 1), "--json"});
            if (shown.code == 0)
                out = shown.data().as_object();
            return shown.code == 0;
        }), screen);
        return out;
    };
    auto const x_of = [](json::object const& character) { return std::stod(std::string{character.at("position").as_string()}); };

    std::map<Expansion, std::uint64_t> guids;
    for (auto const each : cm::relay::test::versions)
    {
        auto const number = std::to_string(static_cast<int>(each));
        // A master of the game leaves without waiting.
        (void)server.ok({"account", "create", "player" + number, "--gm", "2"}, "PLAYER" + number + "\n");
        auto player = enter(each);
        BOOST_REQUIRE((player.create(cm::relay::test::maria()) == ResponseCode::CHAR_CREATE_SUCCESS));
        guids[each] = player.list().value().front().guid;
    }

    std::vector<std::string> victims{"map", "store", "relay", "login"};
    if (version == Expansion::wotlk) // the third fall of the store in ten minutes: the server waits for an administrator
        victims.insert(victims.end(), {"store", "store"});
    int falls = 0;
    int round = 4 * static_cast<int>(version);
    for (auto const& victim : victims)
    {
        int const steps = 5 + (round % 5); // sent and heard
        int const more = round % 7;        // sent, and perhaps heard
        bool const leaves = round % 3 == 0;
        ++round;
        BOOST_TEST_CONTEXT(victim << " killed after " << steps << " steps and " << more << " more" << (leaves ? ", as its player leaves, in " : ", in ") << cm::link::to_string(version))
        {
            auto const guid = guids.at(version);
            auto const before = x_of(kept(version));
            auto player = enter(version);
            BOOST_REQUIRE(player.list().has_value());
            auto const self = player.enter_world(guid);
            BOOST_TEST_REQUIRE(self.has_value(), screen);
            BOOST_TEST(std::abs(static_cast<double>(self->movement.x) - before) < 0.01);
            auto const start = self->movement.x;
            std::uint32_t ms = 1000;
            auto const step = [&](int number) { player.move(guid, {.x = start + static_cast<float>(number)}, ms += 100); };
            for (int i = 1; i <= steps; ++i)
                step(i);
            BOOST_TEST_REQUIRE(player.heard(), screen);
            auto const pid = [&] {
                auto const now = status_of(victim);
                return now.contains("pid") ? now.at("pid").as_int64() : 0;
            };
            auto const old = pid();
            BOOST_TEST_REQUIRE(old != 0);
            for (int i = 1; i <= more; ++i)
                step(steps + i);
            if (leaves)
                player.send(Opcode::CMSG_LOGOUT_REQUEST);
            platform::kill_process(static_cast<platform::Pid>(old));
            if (victim == "store" && ++falls % 3 == 0)
                BOOST_TEST_REQUIRE(eventually([&] { return server.run({"service", "resume"}).code == 0; }), screen);
            if (victim == "login" && !leaves) // it plays on
            {
                step(steps + more + 1);
                BOOST_TEST(player.heard(), screen);
                player.send(Opcode::CMSG_LOGOUT_REQUEST);
            }
            if (victim == "relay")
                BOOST_TEST(player.is_closed(), screen);
            else
                BOOST_TEST(player.comes_out(), screen);
            BOOST_TEST_REQUIRE(eventually([&] { return pid() != 0 && pid() != old && open(); }), screen);

            BOOST_TEST(eventually([&] { return !kept(version).at("in_world").as_bool(); }), screen);
            auto const now = x_of(kept(version));
            auto const walked = now - before;
            BOOST_TEST(std::abs(walked - std::round(walked)) < 0.02); // a step that was made
            BOOST_TEST(walked > -0.02);
            BOOST_TEST(walked < steps + more + 1.02);
            if (victim == "relay") // the map wrote what it had heard
                BOOST_TEST(walked > steps - 0.02);
            if (victim == "login")
                BOOST_TEST(walked > steps + more + (leaves ? 0 : 1) - 0.02);
        }
    }
    // They all play again, once each.
    std::vector<Player> all;
    for (auto const each : cm::relay::test::versions)
    {
        auto& player = all.emplace_back(enter(each));
        BOOST_REQUIRE(player.list().has_value());
        BOOST_TEST(player.enter_world(guids.at(each)).has_value(), screen);
    }
    BOOST_TEST(status_of("map").at("players").as_int64() == 3);
    BOOST_TEST(server.ok({"stop"}).ends_with("stopped\n"));
    BOOST_TEST(centre.ended());
}

} // namespace

// Each at the same time as the others, on a server of its own, where all of them fall one after the other.
BOOST_AUTO_TEST_CASE(services_that_die_while_they_play_1_12_1) { services_die_while_they_play(cm::link::Expansion::classic); }
BOOST_AUTO_TEST_CASE(services_that_die_while_they_play_2_4_3) { services_die_while_they_play(cm::link::Expansion::tbc); }
BOOST_AUTO_TEST_CASE(services_that_die_while_they_play_3_3_5a) { services_die_while_they_play(cm::link::Expansion::wotlk); }

// The administration page of a whole server: open it, watch a service fall and come back, change the password, stop.
BOOST_AUTO_TEST_CASE(the_page_shows_the_server_as_it_lives)
{
    namespace web = cm::web::test;
    Server const server;
    (void)choose_ports(server);
    Running centre{server.with_data({}), server.dir};
    auto const screen = cm::test::lazy([&] { return centre.shown(); });
    StopAtTheEnd const at_the_end{server};
    web::Browser browser{server.web_port};
    BOOST_TEST_REQUIRE(eventually([&] { return browser.get("/api/session").status == 200; }), screen);
    // Its lines reach the screen of `cm` a moment later.
    BOOST_TEST(eventually([&] { return centre.shown().contains("web: the administration page: http://127.0.0.1:"); }), screen);
    // The page itself is there from the first start.
    auto const page = browser.get("/");
    BOOST_TEST(page.status == 200, page.body);
    BOOST_TEST(page.body.contains("<title>CMV2</title>"), page.body);
    BOOST_TEST_REQUIRE(browser.login("admin", "cmangos").status == 200, screen);
    BOOST_TEST_REQUIRE(browser.send("POST", "/api/password", R"({"current":"cmangos","password":"the first one"})").status == 200, screen);
    BOOST_TEST(server.ok({"web", "account", "list"}).contains("admin"));
    (void)server.ok({"realm", "create", "Beside", "--database", "beside.db"});

    web::LivePage live{browser};
    auto const of = [](json::object const& map, std::string_view name) {
        for (auto const& one : map.at("services").as_array())
            if (one.at("name").as_string() == name)
                return one.as_object();
        return json::object{};
    };
    auto const runs = [&](json::object const& map, std::string_view name) {
        auto const one = of(map, name);
        return one.at("answer").as_string() == "fresh" && one.contains("state") && one.at("state").as_string() == "ready";
    };
    auto const all_run = [&](json::object const& map) {
        return map.at("supervisor").at("answer").as_string() == "fresh" && runs(map, "login") && runs(map, "store") && runs(map, "social") && runs(map, "relay") && runs(map, "map") && runs(map, "web");
    };
    auto const first = live.map_where([&](json::object const& map) { return all_run(map) && map.at("login_store").as_string() == "up" && map.at("databases").as_array().size() == 5; });
    BOOST_TEST_REQUIRE(first.has_value(), screen);
    BOOST_TEST(first->at("clients").at("open").as_int64() == 0);
    auto const text = json::serialize(*first);
    for (auto const* file : {"supervisor.db", "login.db", "store.db", "beside.db", "web.db"})
        BOOST_TEST(text.contains(file), text);

    // One falls: seen, then seen back.
    auto const pid = of(*first, "social").at("pid").as_int64();
    platform::kill_process(static_cast<platform::Pid>(pid));
    BOOST_TEST_REQUIRE(live.map_where([&](json::object const& map) { return !runs(map, "social"); }).has_value(), screen);
    auto const back = live.map_where([&](json::object const& map) { return all_run(map) && of(map, "social").at("pid").as_int64() != pid; });
    BOOST_TEST_REQUIRE(back.has_value(), screen);
    BOOST_TEST(of(*back, "social").at("restarts").as_int64() == 1);
    BOOST_TEST(of(*back, "social").at("history").as_array().size() == 3U);

    auto const changed = browser.send("POST", "/api/password", R"({"current":"the first one","password":"a better one"})");
    BOOST_TEST_REQUIRE(changed.status == 200, changed.body);
    BOOST_TEST(live.wait_for_the_end() == 4001);
    BOOST_TEST(web::Browser{server.web_port}.login("admin", "the first one").status == 401);

    // The page itself falls: the game does not notice, the supervisor brings it back, and its user is still in.
    // A session is written just after its answer: on the disk first, here.
    BOOST_TEST_REQUIRE(eventually([&] {
        auto const now = server.run({"status", "--service", "web", "--json"});
        return now.code == 0 && now.data().at("writer").at("waiting").as_int64() == 0;
    }), screen);
    auto const login = of(*back, "login").at("pid").as_int64();
    platform::kill_process(static_cast<platform::Pid>(of(*back, "web").at("pid").as_int64()));
    BOOST_TEST_REQUIRE(eventually([&] { return browser.get("/api/session").status == 200; }), screen);
    BOOST_TEST(browser.get("/api/session").json().at("name").as_string() == "admin");
    web::LivePage again{browser};
    auto const after = again.map_where(all_run);
    BOOST_TEST_REQUIRE(after.has_value(), screen);
    BOOST_TEST(of(*after, "login").at("pid").as_int64() == login);
    BOOST_TEST(of(*after, "web").at("restarts").as_int64() == 1);

    (void)server.ok({"web", "account", "add", "Eve", "--password", "long enough"});
    server.refused(1, {"web", "account", "add", "eve", "--password", "long enough"}, "taken");
    BOOST_TEST(server.ok({"web", "account", "password", "eve"}, "another one\n").contains("Eve"));
    BOOST_TEST(web::Browser{server.web_port}.login("eve", "another one").status == 200);
    (void)server.ok({"web", "account", "remove", "Eve"});
    server.refused(1, {"web", "account", "remove", "admin"}, "last one");
    BOOST_TEST(server.ok({"web", "help"}).contains("cm web account add <name>"));

    // Read meanwhile, as a browser does: Windows forgets what was not read when the other side has gone.
    auto told = std::async(std::launch::async, [&] { return again.wait_for_the_end(std::chrono::seconds{60}); });
    BOOST_TEST(server.ok({"stop"}).ends_with("stopped\n"));
    BOOST_TEST(told.get() == 1001); // told, not cut
    BOOST_TEST(centre.ended());
    BOOST_TEST(centre.code() == 0, screen);
    BOOST_TEST(!centre.shown().contains("a better one"));
}

// Another program on the port of the page: the game is there all the same.
BOOST_AUTO_TEST_CASE(a_page_without_its_port_does_not_hold_the_game)
{
    Server const server;
    auto const port = choose_ports(server);
    asio::io_context io;
    auto taken = std::make_unique<asio::ip::tcp::acceptor>(io, asio::ip::tcp::endpoint{asio::ip::address_v4::loopback(), server.web_port}, false);
    Running centre{server.with_data({}), server.dir};
    auto const screen = cm::test::lazy([&] { return centre.shown(); });
    StopAtTheEnd const at_the_end{server};
    BOOST_TEST_REQUIRE(eventually([&] { return centre.shown().contains("web 4 (web): not ready: the port of the page"); }), screen);
    BOOST_TEST(eventually([&] { return cm::login::test::Wire{port}.connected(); }), screen);
    BOOST_TEST(server.ok({"status"}).contains("web         running"));
    auto const free = cm::link::test::pick_port();
    (void)server.ok({"setting", "set", "web.port", std::to_string(free), "--service", "web"});
    BOOST_TEST(eventually([&] { return cm::web::test::Browser{free}.get("/api/session").status == 200; }), screen);
    BOOST_TEST(eventually([&] { return centre.shown().contains("web 4 (web): ready"); }), screen);
}

// A service that cannot start says why, each time, however soon it ends; it starts once the cause is gone.
BOOST_AUTO_TEST_CASE(why_a_service_does_not_start_is_on_the_screen)
{
    Server const server;
    (void)choose_ports(server);
    auto const lifetime = [&](std::string const& value) {
        auto db = cm::store::Database::open(server.data / "login.db");
        BOOST_REQUIRE(db.has_value());
        auto const& key = cm::login::setting::session_key_lifetime.key;
        BOOST_REQUIRE(db->exec("DELETE FROM setting WHERE setting_key = ?", key).has_value());
        BOOST_REQUIRE(db->exec("INSERT INTO setting (setting_key, value, updated_at) VALUES (?, ?, 0)", key, value).has_value());
    };
    lifetime("wrong");
    Running centre{server.with_data({}), server.dir};
    StopAtTheEnd const at_the_end{server};
    auto const count = [&](std::string const& words) {
        auto const shown = centre.shown();
        int found = 0;
        for (auto at = shown.find(words); at != std::string::npos; at = shown.find(words, at + 1))
            ++found;
        return found;
    };
    auto const screen = cm::test::lazy([&] { return centre.shown(); });
    BOOST_TEST_REQUIRE(eventually([&] { return count("login 1 (login): exited with code 1") >= 3; }), screen);
    lifetime("3600");
    BOOST_TEST(count("login 1 (login): not ready: a setting") >= 3, screen);
    BOOST_TEST(eventually([&] { return server.run({"account", "list"}).code == 0; }), screen);
}

// Another server on the port of the game clients: said, and changed by a command, without a restart.
BOOST_AUTO_TEST_CASE(a_port_already_taken_is_changed_by_a_command)
{
    Server const server;
    auto const port = choose_ports(server);
    asio::io_context io;
    asio::ip::tcp::acceptor const taken{io, asio::ip::tcp::endpoint{asio::ip::address_v4::loopback(), port}, false};
    Running centre{server.with_data({}), server.dir};
    auto const screen = cm::test::lazy([&] { return centre.shown(); });
    StopAtTheEnd const at_the_end{server};
    BOOST_TEST_REQUIRE(eventually([&] { return centre.shown().contains("not ready: the port of the game clients"); }), screen);
    // With the words of the system, in its language.
    BOOST_TEST(server.run({"status", "--service", "login", "--json"}).data().at("clients").as_object().contains("not_listening"));
    auto const free = cm::link::test::pick_port();
    (void)server.ok({"setting", "set", "login.port", std::to_string(free), "--service", "login"});
    BOOST_TEST(eventually([&] { return cm::login::test::Wire{free}.connected(); }), screen);
    BOOST_TEST(eventually([&] { return centre.shown().contains("login 1 (login): ready"); }), screen);
    BOOST_TEST(!centre.shown().contains("login 1 (login): exited"), screen);
}

// Each realm where it is told to be, its characters counted for the players, and nobody else's given to a new one.
BOOST_AUTO_TEST_CASE(realms_and_their_characters)
{
    namespace login = cm::login;
    namespace vault = cm::vault;
    Server const server;
    auto const port = choose_ports(server);
    { // one that is older than the store
        auto earlier = login::db::open_database(server.data / "login.db", "test", 0);
        BOOST_REQUIRE(earlier.has_value());
        BOOST_REQUIRE(earlier->db.exec("INSERT INTO realm (realm_id, name, name_key, port) VALUES (9, 'Old', 'old', ?)", int{cm::link::test::pick_port()}).has_value());
    }
    auto const list = [&] { // as the player sees it: name -> (online, characters)
        std::map<std::string, std::pair<bool, int>> out;
        login::test::Wire wire{port};
        login::test::TestClient client{12340, "player", "s3cret", 2};
        if (!login::test::tcp_login(wire, client).in(client))
            return out;
        if (auto const seen = login::test::realm_list(wire, client))
            for (auto const& realm : seen->realms)
                out[realm.name] = {(realm.flags & login::realm_flag::offline) == 0, realm.characters};
        return out;
    };
    auto const sees = [&](std::string const& realm, bool online, int characters) {
        return eventually([&] {
            auto const all = list();
            auto const one = all.find(realm);
            return one != all.end() && one->second == std::pair{online, characters};
        });
    };
    {
        Running centre{server.with_data({}), server.dir};
        auto const screen = cm::test::lazy([&] { return centre.shown(); });
        StopAtTheEnd const at_the_end{server};
        BOOST_TEST_REQUIRE(eventually([&] { return server.run({"account", "list"}).code == 0; }), screen);
        BOOST_TEST_REQUIRE(eventually([&] { return server.run({"status", "--service", "login", "--json"}).data().at("store").as_string() == "connected"; }), screen);
        (void)server.ok({"account", "create", "player", "--password", "s3cret"});
        (void)server.ok({"realm", "create", "Here"});
        (void)server.ok({"realm", "create", "Beside", "--database", "beside.db"});
        BOOST_TEST(fs::exists(server.data / "beside.db"));
        // No place: no realm.
        server.refused(1, {"realm", "create", "Nowhere", "--database", "no/such/folder/x.db"}, "no place for its characters");
        server.refused(1, {"realm", "create", "Nowhere", "--database", "x.db", "--password", "hush"}, "a file has no password");
        server.refused(1, {"realm", "create", "here"}, "conflict");
        BOOST_TEST(!server.ok({"realm", "list"}).contains("Nowhere"));
        BOOST_TEST(sees("Here", true, 0), screen);
        BOOST_TEST(sees("Old", true, 0), screen);
        BOOST_TEST(sees("Beside", true, 0), screen);
        BOOST_TEST(server.ok({"realm", "set", "Beside", "--expansion", "tbc"}).contains("tbc")); // nobody there yet
        (void)server.ok({"realm", "set", "Beside", "--expansion", "wotlk"});
    }
    // The game will make them; here, the test does.
    for (auto const& [file, realm, names] : std::vector<std::tuple<std::string, int, Words>>{{"store.db", 1, {"Maria", "Marc"}}, {"beside.db", 2, {"Zed"}}})
    {
        auto opened = vault::open_database(server.data / file, "test", 1);
        BOOST_REQUIRE(opened.has_value());
        for (auto const& name : names)
        {
            vault::Character wanted;
            wanted.realm = realm;
            wanted.account = 1;
            wanted.name = name;
            BOOST_REQUIRE(vault::create_character(opened->db, wanted, {}, 1).has_value());
        }
    }
    Running centre{server.with_data({}), server.dir};
    auto const screen = cm::test::lazy([&] { return centre.shown(); });
    StopAtTheEnd const at_the_end{server};
    BOOST_TEST_REQUIRE(sees("Here", true, 2), screen);
    BOOST_TEST_REQUIRE(sees("Beside", true, 1), screen);
    BOOST_TEST(server.ok({"char", "list", "--realm", "2"}).contains("Zed"));
    // Told at once.
    (void)server.ok({"char", "delete", "Marc", "--realm", "1"});
    BOOST_TEST(sees("Here", true, 1), screen);
    server.refused(1, {"realm", "set", "Here", "--expansion", "tbc"}, "its game cannot change any more");
    // Its number again, for another realm: not with these characters.
    (void)server.ok({"realm", "delete", "Here"});
    server.refused(1, {"realm", "create", "Other"}, "another number");
    (void)server.ok({"realm", "create", "Other", "--id", "5"});
    BOOST_TEST(sees("Other", true, 0), screen);

    // Without the store, nobody is told that a realm is there. The supervisor brings it back.
    auto const pid = server.run({"status", "--service", "store", "--json"}).data().at("pid").as_int64();
    platform::kill_process(static_cast<platform::Pid>(pid));
    BOOST_TEST(eventually([&] {
        auto const status = server.run({"status", "--service", "store", "--json"});
        return status.code == 0 && status.data().at("pid").as_int64() != pid;
    }), screen);
    BOOST_TEST(sees("Beside", true, 1), screen);
}
