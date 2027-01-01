// SPDX-License-Identifier: MIT
// The real supervisor in a process of its own (Program.cpp), with a real social service and services that misbehave on demand:
// the ordered start, a service killed, the store killed and the reset of the centre with its guard, a frozen watchdog, the
// supervisor killed and its services found again, orders, holds, the logs, and the stop of everything.
#define BOOST_TEST_MODULE cm_centre
#include <boost/test/included/unit_test.hpp>

#include <cm/test/Parts.h>

#include "centre/Centre.h"
#include "centre/Commands.h"
#include "centre/Database.h"
#include "centre/SelfWatch.h"

#include <cm/admin/Client.h>
#include <cm/admin/Socket.h>
#include <cm/link/test/Ports.h>
#include <cm/paths/Paths.h>
#include <cm/paths/Private.h>
#include <cm/supervise/CentreKeys.h>
#include <cm/supervise/Platform.h>
#include <cm/supervise/Process.h>
#include <cm/supervise/ServiceRuntime.h>
#include <cm/test/Lazy.h>
#include <cm/test/TempDir.h>

#include <boost/asio/io_context.hpp>
#include <boost/asio/local/stream_protocol.hpp>
#include <boost/asio/read_until.hpp>
#include <boost/asio/write.hpp>
#include <boost/json/parse.hpp>
#include <boost/json/serialize.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <csignal>
#endif

namespace
{

namespace fs = std::filesystem;
namespace json = boost::json;
namespace asio = boost::asio;
namespace platform = cm::supervise::platform;
using namespace std::chrono_literals;
using cm::link::test::pick_port;
using cm::supervise::CentreKey;
using Names = std::vector<std::string>;

fs::path program()
{
    auto path = cm::paths::executable_dir() / "cm_centre_program";
    path += cm::paths::executable().extension();
    return path;
}

bool alive(std::int64_t pid)
{
    return pid > 0 && platform::process_tag(static_cast<platform::Pid>(pid)).has_value();
}

bool eventually(std::function<bool()> const& condition, std::chrono::milliseconds timeout = 40s)
{
    auto const until = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < until)
    {
        if (condition())
            return true;
        std::this_thread::sleep_for(50ms);
    }
    return condition();
}

std::string text_of(fs::path const& file)
{
    std::ifstream in{file, std::ios::binary};
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
}

// Quick settings, written before the first start. The ports are outside those the system gives by itself, and reserved for this
// test: the services come back on them.
void prepare(cm::centre::CentreDb& db)
{
    std::map<std::string, std::string> const values{
        {"directory.login_port", std::to_string(pick_port())},
        {"directory.store_port", std::to_string(pick_port())},
        {"directory.social_port", std::to_string(pick_port())},
        {"process.heartbeat_ms", "200"},
        {"process.freeze_timeout_ms", "3000"},
        {"process.connect_timeout_ms", "15000"},
        {"process.stop_grace_ms", "5000"},
        {"restart.delay_min_ms", "200"},
        {"restart.delay_max_ms", "1000"},
        {"memory.sample_ms", "500"},
        {"service.stop_grace_s", "5"},
        {"service.start_wait_s", "15"},
    };
    for (auto const& [key, value] : values)
        BOOST_REQUIRE(db.settings().set(db.db(), key, value, 0));
    BOOST_REQUIRE(db.children().set_listen_port(pick_port()).has_value());
}

class Centre
{
public:
    // What its screen shows, read when it is printed.
    auto log() const { return cm::test::lazy([file = m_dir / "supervisor.out"] { return text_of(file); }); }
    Centre()
    {
        fs::create_directories(m_data);
        auto db = cm::centre::CentreDb::open(m_data, "test");
        BOOST_REQUIRE_MESSAGE(db, (db ? std::string{} : db.error()));
        prepare(**db);
    }
    ~Centre()
    {
        if (running())
        {
            (void)ask("service.shutdown");
            eventually([&] { return !running(); }, 30s);
        }
        for (auto const pid : m_seen)
            if (alive(pid))
                platform::kill_process(static_cast<platform::Pid>(pid)); // only those this test saw
        if (running())
            platform::kill_process(m_process.pid);
        eventually([&] { return !running() && std::ranges::none_of(m_seen, alive); }, 5s);
    }
    Centre(Centre const&) = delete;
    Centre& operator=(Centre const&) = delete;

    [[nodiscard]] fs::path const& data() const { return m_data; }
    [[nodiscard]] std::int64_t pid() const { return m_process.pid; }

    void launch(std::vector<std::string> more = {})
    {
        cm::supervise::LaunchSpec spec;
        spec.program = program();
        spec.arguments = {"--data", cm::paths::to_utf8(m_data)};
        spec.arguments.insert(spec.arguments.end(), more.begin(), more.end());
        spec.working_dir = elsewhere();
        spec.output = m_dir / "supervisor.out";
        auto const launched = cm::supervise::launch(spec);
        BOOST_REQUIRE_MESSAGE(launched, (launched ? std::string{} : launched.error()));
        m_process = *launched;
        m_exit.reset();
    }
    void start(std::vector<std::string> more = {})
    {
        launch(std::move(more));
        BOOST_TEST_REQUIRE(eventually([&] { return ask("service.list").has_value(); }), log());
    }

    // Whether the supervisor runs; its exit code is kept when it does not.
    bool running()
    {
        if (m_process.pid == 0 || m_exit)
            return false;
        auto const check = platform::check_process(m_process.pid, m_process.tag);
        if (check.liveness == platform::Liveness::running)
            return true;
        m_exit = check.exit_code.value_or(-1000);
        return false;
    }
    [[nodiscard]] int exit_code() const { return m_exit.value_or(-1000); }

    void kill()
    {
        platform::kill_process(m_process.pid);
        BOOST_TEST_REQUIRE(eventually([&] { return !running(); }));
    }

    cm::admin::Result command(std::string const& name, json::object args = {})
    {
        auto const answer = cm::admin::ask(m_data, cm::admin::Service::supervisor, {1, name, std::move(args)}, 10s);
        if (!answer)
            return cm::unexpected(cm::admin::ApiError{"no answer", answer.error()});
        return answer->reply.result;
    }
    std::optional<json::value> ask(std::string const& name, json::object args = {})
    {
        auto const result = command(name, std::move(args));
        return result ? std::optional{*result} : std::nullopt;
    }
    json::value ok(std::string const& name, json::object args = {})
    {
        auto const result = command(name, std::move(args));
        BOOST_REQUIRE_MESSAGE(result, name + ": " + (result ? std::string{} : result.error().message));
        return *result;
    }
    std::string refused(std::string const& name, json::object args = {})
    {
        auto const result = command(name, std::move(args));
        BOOST_REQUIRE_MESSAGE(!result, name + " should have been refused");
        return result.error().message;
    }

    std::map<std::string, json::object> services()
    {
        std::map<std::string, json::object> out;
        if (auto const list = ask("service.list"))
            for (auto const& entry : list->at("services").as_array())
            {
                auto const& object = entry.as_object();
                if (auto const pid = object.at("pid").as_int64(); pid > 0)
                    m_seen.insert(pid);
                out[std::string{object.at("service").as_string()}] = object;
            }
        return out;
    }
    json::object service(std::string const& name)
    {
        auto const all = services();
        BOOST_REQUIRE(all.contains(name));
        return all.at(name);
    }
    std::string state(std::string const& name) { return std::string{service(name).at("state").as_string()}; }
    std::int64_t service_pid(std::string const& name) { return service(name).at("pid").as_int64(); }
    std::int64_t failures(std::string const& name) { return service(name).at("failures").as_int64(); }
    std::int64_t restarts(std::string const& name) { return service(name).at("restarts").as_int64(); }
    Names history(std::string const& name)
    {
        Names out;
        auto const of = service(name);
        for (auto const& event : of.at("history").as_array())
            out.emplace_back(event.at("event").as_string());
        return out;
    }
    std::map<std::string, std::int64_t> pids()
    {
        std::map<std::string, std::int64_t> out;
        for (auto const& [name, entry] : services())
            out[name] = entry.at("pid").as_int64();
        return out;
    }

    bool all_ready()
    {
        auto const all = services();
        return all.size() == 6 &&
               std::ranges::all_of(all, [](auto const& entry) { return entry.second.at("state").as_string() == "ready"; });
    }
    // Ready, and the reset that began it is over.
    bool settled(std::int64_t era)
    {
        auto const status = ask("status");
        return status && status->at("reset").at("era").as_int64() == era &&
               status->at("reset").at("state").as_string() == "normal" && all_ready();
    }
    void wait_ready() { BOOST_TEST_REQUIRE(eventually([&] { return all_ready(); }), log()); }

    [[nodiscard]] Names events() const
    {
        Names out;
        std::ifstream in{m_data / "fake" / "events"};
        for (std::string line; std::getline(in, line);)
            out.push_back(line);
        return out;
    }
    // The index of the first event that starts with `prefix`, or -1.
    [[nodiscard]] std::ptrdiff_t event_at(std::string const& prefix) const
    {
        auto const all = events();
        auto const found = std::ranges::find_if(all, [&](auto const& line) { return line.starts_with(prefix); });
        return found == all.end() ? -1 : found - all.begin();
    }
    void ask_for(std::string const& misbehaviour, std::string const& content = {})
    {
        fs::create_directories(m_data / "fake");
        std::ofstream{m_data / "fake" / misbehaviour} << content;
    }
    [[nodiscard]] cm::supervise::LaunchInfo block(std::string const& name) const
    {
        auto const parsed = cm::supervise::LaunchInfo::parse(text_of(m_data / "fake" / (name + ".block")));
        BOOST_REQUIRE_MESSAGE(parsed, (parsed ? std::string{} : parsed.error()));
        return *parsed;
    }

    [[nodiscard]] std::string screen() const { return text_of(m_dir / "supervisor.out"); }
    // Where it is started from: nothing should ever be written there.
    [[nodiscard]] fs::path elsewhere() const
    {
        auto dir = m_dir / "elsewhere";
        fs::create_directories(dir);
        return dir;
    }
    [[nodiscard]] fs::path root() const { return m_dir.path(); }

private:
    cm::test::TempDir m_dir{"cm_centre"};
    fs::path m_data = m_dir / "data";
    cm::supervise::Launched m_process;
    std::optional<int> m_exit;
    std::set<std::int64_t> m_seen;
};

// A console that follows: a subscription on the supervisor's socket.
class Follower
{
public:
    Follower(fs::path const& data, json::object args)
    {
        cm::admin::SocketName const name{cm::admin::socket_path(data, cm::admin::Service::supervisor)};
        BOOST_REQUIRE(name.ok());
        m_socket.connect(asio::local::stream_protocol::endpoint{name.name()});
        cm::admin::Request request{1, "log.follow", std::move(args)};
        request.op = cm::admin::Op::sub;
        asio::write(m_socket, asio::buffer(cm::admin::encode_request(request)));
        read();
    }
    // Reads until it was told this.
    bool shows(std::string const& text)
    {
        auto const until = std::chrono::steady_clock::now() + 20s;
        while (!m_all.contains(text) && std::chrono::steady_clock::now() < until)
        {
            m_io.restart();
            m_io.run_for(50ms);
        }
        return m_all.contains(text);
    }
    [[nodiscard]] std::string const& all() const { return m_all; }

private:
    void read()
    {
        m_socket.async_read_some(asio::buffer(m_buffer), [this](boost::system::error_code const& error, std::size_t size) {
            if (error)
                return;
            m_all.append(m_buffer.data(), size);
            read();
        });
    }
    asio::io_context m_io;
    asio::local::stream_protocol::socket m_socket{m_io};
    std::array<char, 4096> m_buffer{};
    std::string m_all;
};

} // namespace

BOOST_AUTO_TEST_CASE(starts_in_order_restarts_a_killed_service)
{
    Centre centre;
    centre.start();
    centre.wait_ready();
    BOOST_TEST(centre.event_at("store ready") >= 0);
    BOOST_TEST(centre.event_at("login ready") > centre.event_at("store ready"));
    // The launch block: the directory, the centre's key, the client keys of the services.
    auto const key = [&](CentreKey which) {
        auto const loaded = cm::supervise::load_key(cm::supervise::key_path(centre.data(), which), false);
        BOOST_REQUIRE(loaded.has_value());
        return loaded->key.fingerprint().to_string();
    };
    auto const block = centre.block("store");
    BOOST_TEST(block.centre_key.to_string() == key(CentreKey::centre));
    BOOST_TEST(block.extra_value("login_key").value_or("") == key(CentreKey::login));
    BOOST_TEST(block.extra_value("store_key").value_or("") == key(CentreKey::store));
    BOOST_TEST(block.extra_value("social_key").value_or("") == key(CentreKey::social));
    BOOST_TEST(block.extra_value("web_key").value_or("") == key(CentreKey::web));
    BOOST_TEST(block.extra_value("relay_key").value_or("") == key(CentreKey::relay));
    BOOST_TEST(block.extra_value("map_key").value_or("") == key(CentreKey::map));

    // The social service, the real one, answers on its own socket.
    auto const social_status = cm::admin::ask(centre.data(), cm::admin::Service::social, {1, "status", {}}, 5s);
    BOOST_TEST_REQUIRE(social_status.has_value());
    BOOST_TEST_REQUIRE(social_status->reply.result.has_value());
    BOOST_TEST(social_status->reply.result->at("supervised").as_bool());
    BOOST_TEST(social_status->reply.result->at("state").as_string() == "ready");
    BOOST_TEST(social_status->reply.result->at("pid").as_int64() == centre.service_pid("social"));

    // The login service killed: started again alone, without a reset.
    auto const before = centre.pids();
    platform::kill_process(static_cast<platform::Pid>(before.at("login")));
    BOOST_TEST_REQUIRE(eventually([&] {
        auto const now = centre.service_pid("login");
        return now != 0 && now != before.at("login") && centre.state("login") == "ready";
    }), centre.log());
    BOOST_TEST(centre.failures("login") == 1);
    BOOST_TEST(centre.service_pid("store") == before.at("store"));
    BOOST_TEST(centre.service_pid("social") == before.at("social"));
    BOOST_TEST(centre.history("login") == (Names{"started", "crashed", "started"}));
    BOOST_TEST(centre.restarts("login") == 1);
    BOOST_TEST(centre.history("store") == Names{"started"});
    auto const crash = centre.service("login").at("history").at(1);
    BOOST_TEST(crash.at("exit_code").as_int64() == -9);
    BOOST_TEST(crash.at("pid").as_int64() == before.at("login"));
    BOOST_TEST(!centre.block("login").extra_value("centre_reset").has_value());

    // The store killed: never started again alone. The centre is reset, the login service told to forget its sessions.
    auto const login = centre.service_pid("login");
    platform::kill_process(static_cast<platform::Pid>(before.at("store")));
    BOOST_TEST_REQUIRE(eventually([&] { return centre.settled(2); }), centre.log()); // era 1: the first start
    auto const after = centre.pids();
    BOOST_TEST(after.at("store") != before.at("store"));
    BOOST_TEST(after.at("login") != login);
    BOOST_TEST(after.at("social") != before.at("social"));
    BOOST_TEST(after.at("web") == before.at("web")); // it shows all of this: it is not part of it
    BOOST_TEST(centre.failures("store") == 1);
    BOOST_TEST(centre.history("store") == (Names{"started", "crashed", "stopped", "started"}));
    BOOST_TEST(centre.history("social") == (Names{"started", "stopped", "started"}));
    BOOST_TEST(centre.block("login").extra_value("centre_reset").value_or("") == "2");
    BOOST_TEST(centre.event_at("login stop " + std::to_string(login)) >= 0); // told, not killed
    auto const reset = centre.ok("status").at("reset");
    BOOST_TEST(reset.at("resets").as_int64() == 2);
    BOOST_TEST(reset.at("recent_falls").as_array().size() == 1U);
    BOOST_TEST(reset.at("last").at("fall").as_bool());
    BOOST_TEST(!reset.at("waits_for_administrator").as_bool());

    // Its disk refuses writes for too long: it ends by itself, a fall too, and the status says why.
    centre.ask_for("store.disk_fall");
    BOOST_TEST_REQUIRE(eventually([&] { return centre.settled(3); }), centre.log());
    auto const disk = centre.ok("status").at("reset");
    BOOST_TEST(disk.at("recent_falls").as_array().size() == 2U);
    std::string const cause{disk.at("last").at("cause").as_string()};
    BOOST_TEST(cause.contains("disk refused writes"), cause);
    BOOST_TEST(centre.block("login").extra_value("centre_reset").value_or("") == "3");
}

BOOST_AUTO_TEST_CASE(three_falls_of_the_store_halt_the_centre_until_resume)
{
    Centre centre;
    centre.start();
    for (int fall = 1; fall <= 3; ++fall)
    {
        BOOST_TEST_REQUIRE(eventually([&] { return centre.settled(fall); }), centre.log()); // era 1: the first start
        platform::kill_process(static_cast<platform::Pid>(centre.service_pid("store")));
    }
    BOOST_TEST_REQUIRE(eventually([&] {
        auto const all = centre.services();
        return all.size() == 6 && std::ranges::all_of(all, [](auto const& entry) {
            return entry.first == "web" || entry.first == "relay" || entry.first == "map" || (entry.second.at("pid").as_int64() == 0 && entry.second.at("held").as_bool());
        });
    }), centre.log());
    auto const halted = centre.ok("status").at("reset");
    BOOST_TEST(halted.at("state").as_string() == "halted");
    BOOST_TEST(halted.at("waits_for_administrator").as_bool());
    BOOST_TEST(halted.at("recent_falls").as_array().size() == 3U);
    BOOST_TEST(centre.refused("service.start", {{"service", "store"}}).contains("resume"));
    // Who comes to see what is wrong finds the web page, and may restart it.
    BOOST_TEST(centre.state("web") == "ready");
    centre.ok("service.restart", {{"service", "web"}});
    BOOST_TEST_REQUIRE(eventually([&] { return centre.restarts("web") == 1 && centre.state("web") == "ready"; }), centre.log());

    // Still halted after a restart of the supervisor.
    centre.kill();
    centre.start();
    std::this_thread::sleep_for(1s);
    BOOST_TEST(centre.ok("status").at("reset").at("state").as_string() == "halted");
    BOOST_TEST(centre.service_pid("store") == 0);
    BOOST_TEST_REQUIRE(eventually([&] { return centre.state("web") == "ready"; }), centre.log());
    // Held by an operator, it is not freed with the others.
    centre.ok("service.stop", {{"service", "web"}});

    centre.ok("service.resume");
    BOOST_TEST_REQUIRE(eventually([&] { return centre.state("social") == "ready"; }), centre.log());
    BOOST_TEST(centre.state("web") == "held");
    centre.ok("service.start", {{"service", "web"}});
    BOOST_TEST_REQUIRE(eventually([&] { return centre.settled(4); }), centre.log());
    auto const after = centre.ok("status").at("reset");
    BOOST_TEST(!after.at("waits_for_administrator").as_bool());
    BOOST_TEST(after.at("recent_falls").as_array().empty());
    BOOST_TEST(centre.block("login").extra_value("centre_reset").value_or("") == "4");
}

BOOST_AUTO_TEST_CASE(a_frozen_watchdog_is_stopped_then_restarted)
{
    Centre centre;
    centre.ask_for("login.stuck_once");
    centre.start();
    BOOST_TEST_REQUIRE(eventually([&] { return centre.event_at("login stuck") >= 0; }), centre.log());
    BOOST_TEST_REQUIRE(eventually([&] { return centre.failures("login") >= 1 && centre.all_ready(); }), centre.log());
    auto const events = centre.events();
    auto const stuck = events.at(static_cast<std::size_t>(centre.event_at("login stuck"))).substr(std::string{"login stuck "}.size());
    BOOST_TEST(centre.event_at("login stop " + stuck) >= 0); // told, not killed
    BOOST_TEST(std::to_string(centre.service_pid("login")) != stuck);
    BOOST_TEST(centre.screen().contains("frozen"));
}

BOOST_AUTO_TEST_CASE(a_supervisor_that_dies_leaves_its_services_and_the_next_one_finds_them)
{
    Centre centre;
    centre.start();
    centre.wait_ready();
    auto const pids = centre.pids();
    centre.kill();
    std::this_thread::sleep_for(1s);
    for (auto const& [name, pid] : pids)
        BOOST_TEST(alive(pid), name << " outlives its supervisor");

    centre.start();
    centre.wait_ready();
    for (auto const& [name, pid] : pids)
    {
        BOOST_TEST(centre.service_pid(name) == pid, name << " found again, not started again");
        BOOST_TEST(centre.failures(name) == 0);
    }
    BOOST_TEST(centre.screen().contains("re-adopting"));
    BOOST_TEST(centre.ok("status").at("memory_kb").as_int64() > 0);

    // And it stops them as if it had launched them.
    centre.ok("service.shutdown");
    BOOST_TEST_REQUIRE(eventually([&] { return !centre.running(); }), centre.log());
    for (auto const& [name, pid] : pids)
        BOOST_TEST(!alive(pid), name << " stopped");
}

// Its supervisor went once the hold was written, before the service was told: it is told by the next one.
BOOST_AUTO_TEST_CASE(a_service_that_is_held_does_not_go_on_with_the_next_supervisor)
{
    Centre centre;
    centre.start();
    centre.wait_ready();
    auto const web = centre.service_pid("web");
    centre.kill();
    {
        auto db = cm::centre::CentreDb::open(centre.data(), "test");
        BOOST_REQUIRE(db.has_value());
        BOOST_REQUIRE((*db)->note("", cm::centre::CentreDb::hold({"web"}, true)).has_value());
    }
    centre.start();
    BOOST_TEST(eventually([&] { return !alive(web) && centre.state("web") == "held"; }), centre.log());
    BOOST_TEST(eventually([&] { return centre.state("store") == "ready"; }), centre.log());
    BOOST_TEST(centre.failures("store") == 0);
}

BOOST_AUTO_TEST_CASE(the_levels_of_the_logs_change_at_once)
{
    Centre centre;
    centre.start();
    centre.wait_ready();
    auto const store = centre.service_pid("store");
    auto const one = [&](std::string const& command, json::object args) {
        auto const processes = centre.ok(command, std::move(args)).at("processes").as_array();
        BOOST_REQUIRE(processes.size() == 1U);
        BOOST_TEST_MESSAGE(json::serialize(processes));
        return processes.front().as_object();
    };
    // No time said: each decides. Raised: back by itself after 10 minutes. Lowered: kept.
    auto const raised = one("log.level", {{"level", "debug"}, {"process", "store"}});
    BOOST_TEST(raised.at("process").as_string() == "store");
    BOOST_TEST(raised.at("configured").as_string() == "info");
    BOOST_TEST(raised.at("effective").as_string() == "debug");
    BOOST_TEST(raised.at("ordered").as_bool());
    auto const left = one("log.status", {{"process", "store"}}).at("remaining_s").as_int64();
    BOOST_TEST(left > 590);
    BOOST_TEST(left <= 600);
    BOOST_TEST(one("log.level", {{"level", "warning"}, {"process", "supervisor"}}).at("remaining_s").as_int64() == 0);
    BOOST_TEST(one("log.level", {{"level", "detail"}, {"seconds", 60}, {"process", "login"}}).at("effective").as_string() == "detail");
    BOOST_TEST(centre.service_pid("store") == store); // no restart

    auto const all = centre.ok("log.status").at("processes").as_array();
    BOOST_TEST_REQUIRE(all.size() == 7U);
    for (auto const& entry : all)
        BOOST_TEST(entry.at("ok").as_bool(), entry.at("process").as_string().c_str());

    // One that is stopped is said to be; the others answer.
    centre.ok("service.stop", {{"service", "social"}});
    BOOST_TEST_REQUIRE(eventually([&] { return centre.state("social") == "held"; }), centre.log());
    auto const stopped = one("log.level", {{"level", "debug"}, {"process", "social"}});
    BOOST_TEST(!stopped.at("ok").as_bool());
    BOOST_TEST(std::string{stopped.at("error").as_string()}.contains("not running"));

    auto const back = one("log.level", {{"level", "configured"}, {"process", "store"}});
    BOOST_TEST(back.at("effective").as_string() == "info");
    BOOST_TEST(!back.at("ordered").as_bool());
    (void)centre.refused("log.level", {{"level", "verbose"}});
    (void)centre.refused("log.level", {{"level", "debug"}, {"seconds", 8 * 24 * 3600}});
    (void)centre.refused("log.level", {{"level", "debug"}, {"process", "nowhere"}});

    // An order that still runs never holds a service that stops: well within its grace.
    auto const before = std::chrono::steady_clock::now();
    centre.ok("service.shutdown");
    BOOST_TEST_REQUIRE(eventually([&] { return !centre.running(); }), centre.log());
    BOOST_TEST(((std::chrono::steady_clock::now() - before) < 5s));
    BOOST_TEST(!alive(store));
}

BOOST_AUTO_TEST_CASE(following_shows_the_lines_of_the_centre_and_follows_a_restart)
{
    Centre centre;
    centre.start();
    centre.wait_ready();
    auto detailed = std::make_unique<Follower>(centre.data(), json::object{{"process", "login"}, {"level", "debug"}});
    Follower own{centre.data(), {{"process", "supervisor"}}};
    BOOST_TEST_REQUIRE(detailed->shows(R"("process":"login","kind":"followed")"), detailed->all());
    BOOST_TEST_REQUIRE(own.shows(R"("process":"supervisor","kind":"followed")"), own.all());

    centre.ok("log.level", {{"level", "debug"}, {"seconds", 60}, {"process", "login"}});
    BOOST_TEST(detailed->shows("log level debug for 60 s, by order of the centre"), detailed->all());
    // The screen of the supervisor shows it too, with the name of the service.
    BOOST_TEST(eventually([&] { return centre.screen().contains("login: log level debug for 60 s"); }), centre.log());
    centre.ok("log.level", {{"level", "debug"}, {"seconds", 60}, {"process", "supervisor"}});
    BOOST_TEST(own.shows("log level debug for 60 s, by order of the centre"), own.all());
    BOOST_TEST(!own.all().contains("login: ")); // the lines of the others are the screen's only

    // It starts again: its link goes, and it is followed on the new one.
    centre.ok("service.restart", {{"service", "login"}});
    BOOST_TEST(detailed->shows(R"("process":"login","kind":"unlinked")"), detailed->all());
    BOOST_TEST_REQUIRE(eventually([&] { return centre.all_ready(); }), centre.log());
    centre.ok("log.level", {{"level", "warning"}, {"seconds", 60}, {"process", "login"}});
    BOOST_TEST(detailed->shows("log level warning for 60 s, by order of the centre"), detailed->all());
    detailed.reset(); // a console that leaves changes nothing for the others
    centre.ok("log.level", {{"level", "configured"}, {"process", "supervisor"}});
    BOOST_TEST(own.shows("log level back to info"), own.all());
}

BOOST_AUTO_TEST_CASE(service_orders_holds_and_the_ordered_stop)
{
    Centre centre;
    centre.ask_for("store.slow_stop", "500"); // it takes its time to drain
    centre.start();
    centre.wait_ready();

    // Stopped: held, across a restart of the supervisor.
    centre.ok("service.stop", {{"service", "login"}});
    BOOST_TEST_REQUIRE(eventually([&] { return centre.state("login") == "held"; }), centre.log());
    auto const store = centre.service_pid("store");
    auto const social = centre.service_pid("social");
    centre.kill();
    centre.start();
    BOOST_TEST_REQUIRE(eventually([&] { return centre.state("store") == "ready" && centre.state("social") == "ready"; }), centre.log());
    BOOST_TEST(centre.state("login") == "held");
    BOOST_TEST(centre.service_pid("store") == store);

    // Started: the others are not touched. The store is never stopped alone.
    centre.ok("service.start", {{"service", "login"}});
    centre.wait_ready();
    BOOST_TEST(centre.service_pid("store") == store);
    BOOST_TEST(centre.service_pid("social") == social);
    BOOST_TEST(centre.refused("service.stop", {{"service", "store"}}).contains("cm stop"));
    BOOST_TEST(centre.state("store") == "ready");

    // The store restarted: a new era, so everything starts again; nobody fell.
    auto const login = centre.service_pid("login");
    centre.ok("service.restart", {{"service", "store"}});
    BOOST_TEST_REQUIRE(eventually([&] { return centre.settled(2); }), centre.log());
    BOOST_TEST(centre.service_pid("store") != store);
    BOOST_TEST(centre.service_pid("login") != login);
    BOOST_TEST(centre.service_pid("social") != social);
    BOOST_TEST(centre.failures("store") == 0);
    BOOST_TEST(centre.failures("login") == 0);
    BOOST_TEST(centre.block("login").extra_value("centre_reset").has_value());
    BOOST_TEST(centre.ok("status").at("reset").at("recent_falls").as_array().empty());
    BOOST_TEST(centre.history("store") == (Names{"started", "stopped", "started"})); // since this supervisor started
    BOOST_TEST(centre.restarts("store") == 1);

    // The ordered stop: the login service, then the store, then the supervisor.
    auto const pids = centre.pids();
    centre.ok("service.shutdown");
    BOOST_TEST_REQUIRE(eventually([&] { return !centre.running(); }), centre.log());
    BOOST_TEST(centre.exit_code() == 0);
    for (auto const& [name, pid] : pids)
        BOOST_TEST(!alive(pid), name << " stopped");
    auto const login_end = centre.event_at("login end " + std::to_string(pids.at("login")));
    auto const store_stop = centre.event_at("store stop " + std::to_string(pids.at("store")) + " ");
    BOOST_TEST(login_end >= 0);
    BOOST_TEST_REQUIRE(store_stop > login_end);
    // Its grace: service.stop_grace_s (5 s), less the few milliseconds the order took to arrive.
    auto const line = centre.events().at(static_cast<std::size_t>(store_stop));
    auto const grace = std::stoll(line.substr(line.rfind(' ') + 1));
    BOOST_TEST(grace > 4000);
    BOOST_TEST(grace <= 5000);
    BOOST_TEST(centre.event_at("store end " + std::to_string(pids.at("store"))) >= 0); // a clean end
    BOOST_TEST(!fs::exists(cm::admin::socket_path(centre.data(), cm::admin::Service::supervisor)));
}

// Ctrl-C, SIGTERM, a terminal that closes: everything stops, in order, as with `cm stop`.
BOOST_AUTO_TEST_CASE(whatever_ends_the_supervisor_stops_everything)
{
#ifdef _WIN32
    std::vector<int> const ways{0}; // Ctrl-Break, the one that can be sent to another console
#else
    std::vector<int> const ways{SIGINT, SIGTERM, SIGHUP};
#endif
    for (int const way : ways)
    {
        BOOST_TEST_CONTEXT("signal " << way)
        {
            Centre centre;
            centre.ask_for("store.slow_stop", "300");
            centre.start();
            centre.wait_ready();
            auto const pids = centre.pids();
#ifdef _WIN32
            cm::supervise::LaunchSpec spec;
            spec.program = program();
            spec.arguments = {"--interrupt", std::to_string(centre.pid())};
            BOOST_REQUIRE(cm::supervise::launch(spec).has_value());
#else
            BOOST_REQUIRE(::kill(static_cast<pid_t>(centre.pid()), way) == 0);
#endif
            BOOST_TEST_REQUIRE(eventually([&] { return !centre.running(); }), centre.log());
            BOOST_TEST(centre.exit_code() == 0);
            for (auto const& [name, pid] : pids)
                BOOST_TEST(!alive(pid), name << " stopped");
            BOOST_TEST(centre.event_at("store end " + std::to_string(pids.at("store"))) >
                       centre.event_at("login end " + std::to_string(pids.at("login"))));
        }
    }
}

// Asked to stop while it is still starting: nothing more is started, nothing is left.
BOOST_AUTO_TEST_CASE(a_stop_during_the_start_leaves_nothing)
{
    Centre centre;
    centre.start();
    centre.ok("service.shutdown");
    BOOST_TEST_REQUIRE(eventually([&] { return !centre.running(); }), centre.log());
    BOOST_TEST(centre.exit_code() == 0);
    for (auto const& line : centre.events())
        if (auto const cut = line.find(" ready "); cut != std::string::npos)
            BOOST_TEST(!alive(std::stoll(line.substr(cut + 7))), line);
}

BOOST_AUTO_TEST_CASE(a_second_one_on_the_same_data_is_refused)
{
    Centre centre;
    centre.start();
    centre.wait_ready();
    auto const pids = centre.pids();
    cm::supervise::LaunchSpec spec;
    spec.program = program();
    spec.arguments = {"--data", cm::paths::to_utf8(centre.data())};
    spec.output = centre.root() / "second.out";
    auto const second = cm::supervise::launch(spec);
    BOOST_REQUIRE(second.has_value());
    std::optional<int> code;
    BOOST_TEST_REQUIRE(eventually([&] {
        auto const check = platform::check_process(second->pid, second->tag);
        if (check.liveness != platform::Liveness::running)
            code = check.exit_code;
        return code.has_value();
    }));
    BOOST_TEST(*code == 1);
    BOOST_TEST(text_of(spec.output).contains("already runs"), text_of(spec.output));
    BOOST_TEST(centre.pids() == pids);
}

BOOST_AUTO_TEST_CASE(its_files_are_in_its_data_never_where_it_is_started_from)
{
    Centre centre;
    centre.start();
    centre.wait_ready();
    auto const& data = centre.data();
    BOOST_TEST(fs::is_empty(centre.elsewhere()));
    BOOST_TEST(fs::exists(data / "logs" / "supervisor.log"));
    BOOST_TEST(fs::exists(data / "logs" / "social.log"));
    BOOST_TEST(!cm::paths::open_to_others(data / "supervisor.db"));
    for (auto const key : {CentreKey::centre, CentreKey::supervisor, CentreKey::store})
        BOOST_TEST(!cm::paths::open_to_others(cm::supervise::key_path(data, key)));

    auto const given = [&](std::string const& service, cm::link::ProcessKind kind) {
        auto const storage = cm::supervise::storage_of(centre.block(service), kind, data);
        BOOST_REQUIRE(storage.has_value());
        return *storage;
    };
    auto storage = given("login", cm::link::ProcessKind::login);
    BOOST_TEST(std::get<fs::path>(storage.database) == data / "login.db");
    BOOST_TEST(storage.log_dir == data / "logs");

    // Another place for a database, from the next start of its service.
    auto const moved = centre.ok("service.database", {{"service", "login"}, {"location", "../other disk/login.db"}});
    BOOST_TEST(moved.at("database").as_string() == cm::paths::to_utf8(centre.root() / "other disk" / "login.db"));
    centre.ok("service.restart", {{"service", "login"}});
    BOOST_TEST_REQUIRE(eventually([&] { return centre.restarts("login") == 1 && centre.all_ready(); }), centre.log());
    BOOST_TEST(std::get<fs::path>(given("login", cm::link::ProcessKind::login).database) == centre.root() / "other disk" / "login.db");

    // On a server: its password is given apart, and never shown.
    json::object const server{{"service", "login"}, {"location", "mysql://cm@127.0.0.1:3307/login"}, {"password", "s3cret/ é"}};
    auto const shown = json::serialize(centre.ok("service.database", server));
    BOOST_TEST(shown.contains("127.0.0.1:3307"), shown);
    BOOST_TEST(!shown.contains("s3cret"), shown);
    BOOST_TEST(!json::serialize(centre.ok("service.storage")).contains("s3cret"));
    centre.ok("service.restart", {{"service", "login"}});
    BOOST_TEST_REQUIRE(eventually([&] { return centre.restarts("login") == 2 && centre.all_ready(); }), centre.log());
    storage = given("login", cm::link::ProcessKind::login);
    BOOST_TEST(std::get<cm::store::ServerOptions>(storage.database).password == "s3cret/ é");
    BOOST_TEST(!centre.screen().contains("s3cret"));
    BOOST_TEST(centre.refused("service.database", {{"service", "login"}, {"location", "mysql://cm:s3cret@host/login"}}).contains("password"));
    (void)centre.refused("service.database", {{"service", "login"}, {"location", "oracle://host/login"}});
    (void)centre.refused("service.database", {{"service", "store"}, {"password", "x"}}); // a file
}

BOOST_AUTO_TEST_CASE(its_logs_go_where_it_is_told)
{
    Centre centre;
    auto const logs = centre.root() / "journaux";
    centre.start({"--logs", cm::paths::to_utf8(logs)});
    centre.wait_ready();
    BOOST_TEST(fs::exists(logs / "supervisor.log"));
    BOOST_TEST(fs::exists(logs / "social.log"));
    BOOST_TEST(!fs::exists(centre.data() / "logs"));
    centre.ok("service.shutdown");
    BOOST_TEST_REQUIRE(eventually([&] { return !centre.running(); }), centre.log());
    auto db = cm::centre::CentreDb::open(centre.data(), "test"); // kept for the next starts
    BOOST_REQUIRE(db.has_value());
    BOOST_TEST((*db)->settings().text(cm::centre::setting::log_dir) == cm::paths::to_utf8(logs));
}

BOOST_AUTO_TEST_CASE(settings_are_changed_while_it_runs)
{
    Centre centre;
    centre.start();
    centre.wait_ready();
    auto const level = centre.ok("setting.set", {{"key", "log.level"}, {"value", "debug"}});
    BOOST_TEST(level.at("applies").as_string() == "now");
    auto const status = centre.ok("log.status", {{"process", "supervisor"}}).at("processes").at(0);
    BOOST_TEST(status.at("configured").as_string() == "debug");
    BOOST_TEST(!status.at("ordered").as_bool());
    BOOST_TEST(centre.ok("setting.set", {{"key", "service.stop_grace_s"}, {"value", "7"}}).at("applies").as_string() == "next_start");
    (void)centre.refused("setting.set", {{"key", "log.level"}, {"value", "loud"}});
}

// On one machine, the services take the local socket by themselves; a setting puts everything on the network.
BOOST_AUTO_TEST_CASE(the_services_take_the_local_socket_unless_told_not_to)
{
    Centre centre;
    centre.start();
    centre.wait_ready();
    for (auto const& [name, entry] : centre.services())
        BOOST_TEST(entry.at("link").as_string() == "local", name);
    BOOST_TEST(centre.ok("setting.set", {{"key", "link.transport"}, {"value", "network"}}).at("applies").as_string() == "next_start");
    centre.ok("service.shutdown");
    BOOST_TEST_REQUIRE(eventually([&] { return !centre.running(); }), centre.log());
    centre.start();
    centre.wait_ready();
    for (auto const& [name, entry] : centre.services())
        BOOST_TEST(entry.at("link").as_string() == "network", name);
    auto const social = cm::admin::ask(centre.data(), cm::admin::Service::social, {1, "status", {}}, 5s);
    BOOST_TEST_REQUIRE(social.has_value());
    BOOST_TEST(social->reply.result->at("link").as_string() == "network");
}

// Its commands: each one of the table has its handler.
BOOST_AUTO_TEST_CASE(every_command_is_answered)
{
    cm::test::TempDir const dir{"cm_centre"};
    auto db = cm::centre::CentreDb::open(dir, "test");
    BOOST_REQUIRE(db.has_value());
    cm::admin::Dispatcher dispatcher{"supervisor", cm::centre::centre_commands()};
    cm::centre::add_commands(dispatcher, {**db, [] { return nullptr; }, [] {}, {}});
    for (auto const& command : cm::centre::centre_commands())
        BOOST_TEST(dispatcher.handles(command.name), command.name);
    auto const early = dispatcher.dispatch({1, "service.list", {}}, {"x"});
    BOOST_REQUIRE(!early.has_value());
    BOOST_TEST(early.error().code == "unavailable");
}

// The window that closes leaves a few seconds: hurry() tells everyone at once, whatever the order had come to.
BOOST_AUTO_TEST_CASE(in_a_hurry_every_service_is_told_at_once)
{
    cm::test::TempDir const dir{"cm_centre"};
    fs::create_directories(dir / "fake");
    fs::create_directories(dir / "logs");
    std::ofstream{dir / "fake" / "login.slow_stop"} << "2000";
    auto db = cm::centre::CentreDb::open(dir, "test");
    BOOST_REQUIRE(db.has_value());
    prepare(**db);
    cm::log::Log log;
    asio::io_context io;
    cm::centre::CentreOptions options;
    options.data_dir = dir.path();
    options.program = program();
    options.log = &log;
    auto created = cm::centre::Centre::create(io.get_executor(), **db, std::move(options));
    BOOST_REQUIRE_MESSAGE(created, (created ? std::string{} : created.error()));
    auto const centre = *created;
    BOOST_REQUIRE(centre->start().has_value());
    auto const run_until = [&](std::function<bool()> const& condition) {
        return eventually([&] {
            io.restart();
            io.run_for(20ms);
            return condition();
        });
    };
    auto const says = [&](std::string const& text) { return text_of(dir / "fake" / "events").contains(text); };
    BOOST_TEST_REQUIRE(run_until([&] { return says("login ready"); }));
    bool over = false;
    (void)centre->shutdown([&] { over = true; });
    BOOST_TEST_REQUIRE(run_until([&] { return says("login stop"); }));
    BOOST_TEST(!says("store stop")); // in order: it waits for the login service
    centre->hurry();
    BOOST_TEST_REQUIRE(run_until([&] { return says("store stop"); }));
    BOOST_TEST(!says("login end")); // which has not finished
    BOOST_TEST(run_until([&] { return over; }));
    BOOST_TEST(says("login end"));
    BOOST_TEST(says("store end"));
}

BOOST_AUTO_TEST_CASE(the_supervisor_says_when_its_own_thread_is_held)
{
    std::mutex mutex;
    std::string said;
    cm::log::Log log;
    log.add_function({.call = [&](cm::log::Level, std::string_view line) {
        std::lock_guard const lock{mutex};
        said += line;
    }});
    auto const told = [&] {
        BOOST_TEST(log.flush());
        std::lock_guard const lock{mutex};
        return said;
    };
    asio::io_context io;
    {
        cm::centre::SelfWatch const watch{io, log, 1s};
        io.run_for(1500ms); // it runs: nothing to say
        BOOST_TEST(told() == "");
        std::this_thread::sleep_for(2s);
        BOOST_TEST(told().contains("nothing is supervised meanwhile"));
        io.run_for(1s);
        BOOST_TEST(told().contains("runs again"));
    }
}

// Its database takes nothing for a while (here, another program holds it): the services are supervised all the same, an order that
// would not be kept is refused, and what happened meanwhile is written once it can be.
BOOST_AUTO_TEST_CASE(a_database_that_takes_nothing_does_not_hold_the_supervision)
{
    Centre centre;
    centre.start();
    centre.wait_ready();
    auto const before = centre.pids();
    auto db = cm::store::Database::open(centre.data() / "supervisor.db", {.create = false});
    BOOST_REQUIRE(db.has_value());
    BOOST_TEST_REQUIRE(db->execute_script("BEGIN IMMEDIATE").has_value());
    platform::kill_process(static_cast<platform::Pid>(before.at("social")));
    auto longest = std::chrono::steady_clock::duration::zero();
    BOOST_TEST_REQUIRE(eventually([&] {
        auto const asked = std::chrono::steady_clock::now();
        auto const social = centre.service("social");
        longest = std::max(longest, std::chrono::steady_clock::now() - asked);
        return social.at("state").as_string() == "ready" && social.at("pid").as_int64() != before.at("social");
    }), centre.log());
    BOOST_TEST((longest < 4s), centre.log()); // it waited 5 s for each thing it had to write
    BOOST_TEST(centre.refused("service.stop", {{"service", "web"}}).contains("cannot be written now"));
    BOOST_TEST(centre.refused("setting.set", {{"key", "service.stop_grace_s"}, {"value", "7"}}).contains("busy"));
    auto after = centre.pids();
    auto const social = after.at("social");
    after["social"] = before.at("social");
    BOOST_TEST((after == before), centre.log()); // the others saw nothing
    BOOST_TEST(centre.screen().contains("supervisor.db takes nothing now"));
    BOOST_TEST(centre.screen().contains("the disk has not taken for 5 s that it runs")); // it was awaited, not for ever

    BOOST_TEST_REQUIRE(db->execute_script("ROLLBACK").has_value());
    BOOST_TEST(eventually([&] { return centre.command("service.stop", {{"service", "web"}}).has_value(); }), centre.log());
    BOOST_TEST(eventually([&] { return db->scalar_int64("SELECT pid FROM supervise_child WHERE id = 3").value_or(std::nullopt).value_or(0) == social; }));
    BOOST_TEST(eventually([&] { return centre.state("web") == "held"; }), centre.log());
    centre.kill();
    centre.start();
    BOOST_TEST(eventually([&] { return centre.state("social") == "ready"; }), centre.log());
    BOOST_TEST(centre.service_pid("social") == social);
    BOOST_TEST(centre.state("web") == "held");
}

// A server made before the web page was one of the services: it keeps its orders and gets the new one.
BOOST_AUTO_TEST_CASE(a_database_of_before_the_web_page_learns_of_it)
{
    cm::test::TempDir const dir{"cm_centre"};
    using cm::centre::CentreDb;
    {
        auto before = CentreDb::schema();
        before.migrations.resize(1);
        auto db = cm::store::Database::open(dir / "supervisor.db");
        BOOST_REQUIRE(db.has_value());
        BOOST_REQUIRE(cm::store::migrate(*db, before, {"before", 1, true}).has_value());
        BOOST_REQUIRE(!db->exec("INSERT INTO service_hold (service, held_at) VALUES ('web', 1)").has_value());
        BOOST_REQUIRE(db->exec("INSERT INTO service_hold (service, held_at) VALUES ('social', 1)").has_value());
        BOOST_REQUIRE(db->exec("UPDATE service_database SET place = 'elsewhere.db' WHERE service = 'login'").has_value());
    }
    auto db = CentreDb::open(dir, "test");
    BOOST_REQUIRE_MESSAGE(db, (db ? std::string{} : db.error()));
    BOOST_TEST((*db)->database_of("login").value() == "elsewhere.db");
    BOOST_TEST((*db)->database_of("web").value() == "web.db");
    BOOST_TEST_REQUIRE((*db)->note("", CentreDb::hold({"web"}, true)).has_value());
    BOOST_TEST((*db)->holds().value().size() == 2U);
    BOOST_TEST((*db)->note("", CentreDb::hold({"map"}, true)).has_value()); // later than the page too
    BOOST_TEST_REQUIRE((*db)->note("", CentreDb::hold({"map"}, false)).has_value());
    cm::supervise::Profile profile;
    profile.name = "web";
    profile.kind = cm::link::ProcessKind::web;
    profile.binary = profile.data_dir = dir.path();
    BOOST_TEST((*db)->children().put_profile(profile).has_value());
    cm::supervise::ChildRecord child;
    child.id = 4;
    child.kind = cm::link::ProcessKind::web;
    child.profile = "web";
    child.keys = {{cm::link::ProcessKind::web, {}}};
    BOOST_TEST_REQUIRE((*db)->children().put_child(child).has_value());
    auto const children = (*db)->children().children();
    BOOST_REQUIRE(children.has_value());
    BOOST_TEST_REQUIRE(children->size() == 1U);
    BOOST_TEST((children->front().keys.at(0).kind == cm::link::ProcessKind::web));
}

BOOST_AUTO_TEST_CASE(its_database_says_where_each_service_keeps_its_own)
{
    cm::test::TempDir const dir{"cm_centre"};
    using cm::centre::CentreDb;
    // No centre here yet: the default place, and nothing is made.
    auto const none = CentreDb::stored_place(dir, "login");
    BOOST_TEST_REQUIRE(none.has_value());
    BOOST_TEST(!none->has_value());
    BOOST_TEST(!fs::exists(dir / "supervisor.db"));
    {
        auto db = CentreDb::open(dir, "test");
        BOOST_REQUIRE_MESSAGE(db, (db ? std::string{} : db.error()));
        for (std::string const service : {"login", "store", "social", "web"})
            BOOST_TEST((*db)->database_of(service).value() == service + ".db");
        BOOST_TEST((*db)->settings().text(cm::centre::setting::log_dir) == "logs");
        BOOST_TEST((*db)->note("", CentreDb::place_database("store", "mysql://cm:secret@host:3306/store")).has_value());
        BOOST_TEST(!(*db)->note("", CentreDb::place_database("relay", "x")).has_value());
        BOOST_TEST(!(*db)->database_of("relay").has_value());
    }
#ifndef _WIN32
    // Private again at each open, whatever was done to it.
    fs::permissions(dir / "supervisor.db", fs::perms::group_read | fs::perms::others_read, fs::perm_options::add);
#endif
    auto db = CentreDb::open(dir, "test");
    BOOST_REQUIRE(db.has_value());
    BOOST_TEST(!cm::paths::open_to_others(dir / "supervisor.db"));

    // Read while the supervisor has it open, for the commands that work on a stopped service.
    auto const server = CentreDb::stored_place(dir, "store");
    BOOST_TEST_REQUIRE(server.has_value());
    BOOST_TEST(std::get<cm::store::ServerOptions>(server->value()).password == "secret");
    BOOST_TEST_REQUIRE((*db)->note("", CentreDb::place_database("login", "../other disk/login.db")).has_value());
    BOOST_TEST(std::get<fs::path>(CentreDb::stored_place(dir, "login").value().value()) ==
               (dir.path().parent_path() / "other disk" / "login.db"));
    BOOST_TEST_REQUIRE((*db)->note("", CentreDb::place_database("social", "oracle://me:secret@host/x")).has_value());
    auto const unknown = CentreDb::stored_place(dir, "social");
    BOOST_TEST_REQUIRE(!unknown.has_value()); // said, never replaced by the default place
    BOOST_TEST(!unknown.error().contains("secret"), unknown.error());
}
