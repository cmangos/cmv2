// SPDX-License-Identifier: MIT
// The web service as it runs, in this process: browsers on its port, an administrator on its socket, the other services played here.
#define BOOST_TEST_MODULE cm_web_service
#include <boost/test/included/unit_test.hpp>

#include <cm/test/Parts.h>

#include "web/db/Database.h"
#include "web/server/Orders.h"
#include "web/server/Sessions.h"
#include "web/server/WebService.h"
#include "web/server/testing/PageClient.h"

#include <cm/admin/ApiServer.h>
#include <cm/admin/Client.h>
#include <cm/admin/Dispatcher.h>
#include <cm/admin/Socket.h>
#include <cm/link/test/Ports.h>
#include <cm/log/Log.h>
#include <cm/test/Lazy.h>
#include <cm/test/TempDir.h>

#include <boost/asio/local/stream_protocol.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/read_until.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <ctime>
#include <deque>
#include <format>
#include <fstream>
#include <functional>
#include <future>
#include <limits>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using namespace cm;
using namespace cm::web;
using namespace std::chrono_literals;
using cm::web::test::Browser;
using cm::web::test::LivePage;
using cm::web::test::Reply;
using cm::web::test::Wire;
namespace fs = std::filesystem;
namespace json = boost::json;
namespace asio = boost::asio;

namespace
{

constexpr std::string_view index_text = "<!doctype html><title>cm</title>";

bool eventually(std::function<bool()> const& condition, std::chrono::milliseconds timeout = 20s)
{
    auto const until = std::chrono::steady_clock::now() + timeout;
    while (!condition())
    {
        if (std::chrono::steady_clock::now() >= until)
            return false;
        std::this_thread::sleep_for(10ms);
    }
    return true;
}

struct Server
{
    explicit Server(std::function<void(WebServiceOptions&)> given = {}) : change(std::move(given))
    {
        log.add_function({.level = log::Level::debug, .call = [this](log::Level, std::string_view line) {
                              std::lock_guard const lock{mutex};
                              lines += line;
                              lines += '\n';
                          }});
        fs::create_directories(dir / "web" / "assets");
        std::ofstream{dir / "web" / "index.html", std::ios::binary} << index_text;
        std::ofstream{dir / "web" / "assets" / "app-1.js", std::ios::binary} << "code";
        set(setting::port.key, std::to_string(port));
    }
    ~Server() { stop(); }
    Server(Server const&) = delete;
    Server& operator=(Server const&) = delete;

    void set(std::string_view key, std::string const& value) const // before the start
    {
        auto opened = open_database(dir / "web.db", "test", 0);
        BOOST_REQUIRE(opened.has_value());
        auto settings = store::Settings::load(opened->db, setting::all);
        BOOST_REQUIRE(settings.has_value());
        BOOST_REQUIRE(settings->set(opened->db, key, value, 0).has_value());
    }
    Server& start()
    {
        WebServiceOptions options;
        options.data_dir = dir.path();
        options.program_dir = dir.path();
        options.database = dir / "web.db";
        options.log = &log;
        options.cost = {.log_n = 4, .r = 8, .p = 1};
        options.port_retry = 100ms;
        options.pages_check = 100ms;
        options.watch_period = 100ms;
        options.watch_patience = 100ms;
        options.clock = [this] { return now.load(); };
        options.on_listening = [this](std::string const& why) {
            std::lock_guard const lock{mutex};
            listening.push_back(why);
        };
        if (change)
            change(options);
        auto opened = WebService::open(std::move(options));
        BOOST_REQUIRE_MESSAGE(opened, (opened ? std::string{} : opened.error()));
        service = std::move(*opened);
        thread = std::thread{[this] { service->run(); }};
        BOOST_TEST_REQUIRE(eventually([&] {
            std::lock_guard const lock{mutex};
            return !listening.empty();
        }));
        return *this;
    }
    void stop()
    {
        if (!service)
            return;
        service->stop();
        thread.join();
        service.reset();
        std::lock_guard const lock{mutex};
        listening.clear();
    }

    admin::Result command(std::string const& name, json::object args = {}) const
    {
        auto const answer = admin::ask(dir, admin::Service::web, {1, name, std::move(args)}, 30s);
        if (!answer)
            return cm::unexpected(admin::ApiError{"no_answer", answer.error()});
        return answer->reply.result;
    }
    json::value ok(std::string const& name, json::object args = {}) const
    {
        auto result = command(name, std::move(args));
        BOOST_REQUIRE_MESSAGE(result, name << ": " << (result ? std::string{} : result.error().message));
        return std::move(*result);
    }
    std::string refused(std::string const& name, json::object args = {}) const
    {
        auto const result = command(name, std::move(args));
        BOOST_REQUIRE_MESSAGE(!result, name << " should have been refused");
        return result.error().code + ": " + result.error().message;
    }
    [[nodiscard]] Browser browser() const { return Browser{port}; }
    // One that is in; with nothing given, after the first password was changed: it does nothing else.
    [[nodiscard]] Browser logged_in(std::string password = {}) const
    {
        if (password.empty())
        {
            if (ok("web.account.list").at("accounts").as_array().front().at("default_password").as_bool())
                ok("web.account.password", {{"name", "admin"}, {"password", "a better one"}});
            password = "a better one";
        }
        auto out = browser();
        auto const reply = out.login("admin", password);
        BOOST_TEST_REQUIRE(reply.status == 200, reply.body);
        return out;
    }
    // Soon: the log has its own thread.
    bool said(std::string const& text)
    {
        return eventually([&] {
            std::lock_guard const lock{mutex};
            return lines.contains(text);
        }, 5s);
    }
    std::string all_said()
    {
        std::lock_guard const lock{mutex};
        return lines;
    }

    std::uint16_t port = link::test::pick_port();
    std::function<void(WebServiceOptions&)> change;
    cm::test::TempDir dir{"cm_web_service"};
    std::atomic<std::int64_t> now{1'800'000'000};
    std::mutex mutex; // what follows
    std::string lines;
    std::vector<std::string> listening;
    log::Log log;
    std::unique_ptr<WebService> service;
    std::thread thread;
};

// A service played here: it keeps what it is asked, and may take its time.
class Played
{
public:
    Played(admin::Service which, fs::path const& data, std::string status = R"({"pid":5,"state":"ready"})")
        : m_acceptor(m_io), m_status(std::move(status))
    {
        admin::SocketName const name{admin::socket_path(data, which)};
        asio::local::stream_protocol::endpoint const endpoint{name.name()};
        m_acceptor.open(endpoint.protocol());
        m_acceptor.bind(endpoint);
        m_acceptor.listen(16);
        accept();
        m_thread = std::thread{[this] { m_io.run(); }};
    }
    ~Played()
    {
        asio::post(m_io, [this] { m_io.stop(); });
        m_thread.join();
    }
    Played(Played const&) = delete;
    Played& operator=(Played const&) = delete;

    void answer(bool wanted)
    {
        asio::post(m_io, [this, wanted] {
            m_answers = wanted;
            if (wanted)
                for (auto const& [client, id] : std::exchange(m_owed, {}))
                    reply(client, id);
        });
    }
    void refuse() { m_refuses = true; } // whatever is not `status`
    // To who follows the log: once for each subscription that is open, as the supervisor's `log.follow` does.
    void tell(json::value const& event)
    {
        asio::post(m_io, [this, event] { tell_now(event); });
    }
    // What it has to say while the next subscriptions are asked for, one pair for each: the first before it answers, so to those
    // there were; the second at once after, to these and to the new one.
    void tell_around_the_next(std::vector<std::pair<json::value, json::value>> events)
    {
        asio::post(m_io, [this, events = std::move(events)]() mutable { m_around.assign(events.begin(), events.end()); });
    }
    void hang_up() // on who follows
    {
        asio::post(m_io, [this] {
            boost::system::error_code ignored;
            m_subs.clear();
            if (auto const gone = std::exchange(m_follower, nullptr))
                (void)gone->socket.shutdown(asio::socket_base::shutdown_both, ignored);
        });
    }
    // What it was asked to follow: "info", "debug", "over" when one ends.
    std::vector<std::string> followed()
    {
        std::vector<std::string> out;
        for (auto const& line : asked())
            if (auto const request = json::parse(line); request.at("op").as_string() == "unsub")
                out.emplace_back("over");
            else if (request.at("op").as_string() == "sub")
                out.push_back(std::string{request.at("args").at("level").as_string()});
        return out;
    }
    // What it was asked, but for `status` and the log: "name {args}".
    std::vector<std::string> orders()
    {
        std::vector<std::string> out;
        for (auto const& line : asked())
            if (auto const request = json::parse(line); request.at("op").as_string() == "cmd" && request.at("name").as_string() != "status")
                out.push_back(std::string{request.at("name").as_string()} + ' ' + json::serialize(request.at("args")));
        return out;
    }
    std::vector<std::string> asked()
    {
        std::lock_guard const lock{m_mutex};
        return m_asked;
    }
    int connections() const { return m_connections; }

private:
    struct Client
    {
        explicit Client(asio::local::stream_protocol::socket given) : socket(std::move(given)) {}
        std::string in;
        asio::local::stream_protocol::socket socket;
    };
    void accept()
    {
        m_acceptor.async_accept([this](boost::system::error_code const& error, asio::local::stream_protocol::socket socket) {
            if (error)
                return;
            ++m_connections;
            read(std::make_shared<Client>(std::move(socket)));
            accept();
        });
    }
    void read(std::shared_ptr<Client> const& client)
    {
        asio::async_read_until(client->socket, asio::dynamic_buffer(client->in), '\n', [this, client](boost::system::error_code const& error, std::size_t size) {
            if (error)
                return;
            auto const line = client->in.substr(0, size);
            client->in.erase(0, size);
            {
                std::lock_guard const lock{m_mutex};
                m_asked.push_back(line);
            }
            auto const request = json::parse(line);
            auto const id = request.at("id").as_int64();
            if (request.at("op").as_string() != "cmd")
            {
                bool const asks = request.at("op").as_string() == "sub";
                std::pair<json::value, json::value> around;
                if (asks && !m_around.empty())
                {
                    around = std::move(m_around.front());
                    m_around.pop_front();
                    tell_now(around.first);
                }
                if (!asks)
                    m_subs.erase(request.at("sub").as_int64());
                else
                {
                    if (std::exchange(m_follower, client) != client)
                        m_subs.clear();
                    m_subs.insert(id);
                }
                boost::system::error_code ignored;
                (void)asio::write(client->socket, asio::buffer(admin::encode_reply(id, json::object{})), ignored);
                if (!around.second.is_null())
                    tell_now(around.second);
            }
            else if (request.at("name").as_string() != "status" && m_refuses)
            {
                boost::system::error_code ignored;
                (void)asio::write(client->socket, asio::buffer(admin::encode_reply(id, cm::unexpected(admin::make_error(admin::code::conflict, "not now")))), ignored);
            }
            else if (m_answers)
                reply(client, id);
            else
                m_owed.emplace_back(client, id);
            read(client);
        });
    }
    void tell_now(json::value const& event)
    {
        boost::system::error_code ignored;
        for (auto const sub : m_subs)
            (void)asio::write(m_follower->socket, asio::buffer(admin::encode_event(sub, "log", event)), ignored);
    }
    void reply(std::shared_ptr<Client> const& client, std::int64_t id) const
    {
        boost::system::error_code ignored;
        (void)asio::write(client->socket, asio::buffer(admin::encode_reply(id, json::parse(m_status))), ignored);
    }

    asio::io_context m_io;
    asio::local::stream_protocol::acceptor m_acceptor;
    std::string m_status;
    bool m_answers = true;
    std::vector<std::pair<std::shared_ptr<Client>, std::int64_t>> m_owed;
    std::shared_ptr<Client> m_follower;
    std::set<std::int64_t> m_subs; // of m_follower
    std::deque<std::pair<json::value, json::value>> m_around;
    std::atomic<int> m_connections{0};
    std::atomic<bool> m_refuses{false};
    std::mutex m_mutex;
    std::vector<std::string> m_asked;
    std::thread m_thread;
};

std::string answer_of(json::object const& map, std::string_view name)
{
    for (auto const& one : map.at("services").as_array())
        if (one.at("name").as_string() == name)
            return std::string{one.at("answer").as_string()};
    return {};
}

} // namespace

// --- Who gets in ------------------------------------------------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(the_first_account_opens_the_page_and_changes_its_password)
{
    Server server;
    server.start();
    BOOST_TEST(server.said("cm web account password admin"));
    auto browser = server.browser();
    BOOST_TEST_REQUIRE(eventually([&] { return browser.get("/").status == 200; }));
    BOOST_TEST(browser.get("/").body == index_text);
    auto const nobody = browser.get("/api/session").json();
    BOOST_TEST(nobody.at("name").is_null());
    BOOST_TEST(nobody.at("default_password").as_bool());
    BOOST_TEST(LivePage{browser}.opening.status == 401);

    auto const in = browser.login("ADMIN", "cmangos");
    BOOST_TEST_REQUIRE(in.status == 200);
    BOOST_TEST(in.json().at("name").as_string() == "admin");
    auto const cookie = in.header("set-cookie");
    BOOST_TEST(cookie.contains("; HttpOnly; SameSite=Strict"), cookie);
    BOOST_TEST(browser.cookie.size() == std::string{"cm_session="}.size() + 64); // 256 bits
    BOOST_TEST(!cookie.contains("Secure"));
    // To change it, and for nothing else.
    BOOST_TEST(in.json().at("own_default_password").as_bool());
    BOOST_TEST(LivePage{browser}.opening.status == 403);
    for (auto const* path : {"/api/order", "/api/logs", "/api/game"})
        BOOST_TEST(browser.send("POST", path, "{}").error() == "first_password", path);
    BOOST_TEST(browser.get("/game/icons/any.png").error() == "first_password");

    auto const change = [&](std::string const& current, std::string const& wanted) {
        return browser.send("POST", "/api/password", json::serialize(json::object{{"current", current}, {"password", wanted}}));
    };
    BOOST_TEST(change("wrong one", "a better one").error() == "wrong_password");
    BOOST_TEST(change("cmangos", "short").error() == "password_length");
    BOOST_TEST(change("cmangos", "cmangos").error() == "default_password");
    auto old = browser;
    auto elsewhere = server.logged_in("cmangos");
    auto const changed = change("cmangos", "a better one");
    BOOST_TEST_REQUIRE(changed.status == 200, changed.body);
    BOOST_TEST(!changed.json().at("default_password").as_bool());
    // Every session of before is over; this browser has a new one, which does everything.
    LivePage page{browser};
    BOOST_TEST_REQUIRE(page.opening.status == 101);
    BOOST_TEST(!json::parse(page.text().value()).at("default_password").as_bool());
    BOOST_TEST(change("a better one", "a better one").status == 200);
    BOOST_TEST(page.wait_for_the_end() == 4001); // the pages of before too
    BOOST_TEST(old.get("/api/session").json().at("name").is_null());
    BOOST_TEST(elsewhere.get("/api/session").json().at("name").is_null());
    BOOST_TEST(browser.get("/api/session").json().at("name").as_string() == "admin");
    BOOST_TEST(server.browser().login("admin", "cmangos").status == 401);

    // As the restart finds it: the password, and who is logged in.
    server.stop();
    server.start();
    BOOST_TEST(browser.get("/api/session").json().at("name").as_string() == "admin");
    BOOST_TEST(old.get("/api/session").json().at("name").is_null());
    BOOST_TEST(LivePage{browser}.opening.status == 101);
    (void)server.logged_in("a better one");
    BOOST_TEST(browser.send("POST", "/api/logout", "{}").status == 200);
    BOOST_TEST(old.get("/api/session").json().at("name").is_null());
    auto const all = server.all_said();
    BOOST_TEST(!all.contains("a better one"), all);
}

BOOST_AUTO_TEST_CASE(until_the_first_password_is_changed_this_machine_only)
{
    std::atomic<bool> here{true};
    Server server{[&](WebServiceOptions& options) { options.is_here = [&](auto const&, auto const&) { return here.load(); }; }};
    server.set(setting::address.key, "0.0.0.0");
    server.start();
    auto browser = server.logged_in("cmangos");
    here = false;
    for (auto const* path : {"/", "/api/session", "/assets/app-1.js", "/nothing"})
        BOOST_TEST(browser.get(path).status == 403, path);
    BOOST_TEST(browser.login("admin", "cmangos").status == 403);
    BOOST_TEST(LivePage{browser}.opening.status == 403);
    here = true;
    // Through a program that passes requests on: who asks is not here. Its word is never taken for anything else.
    for (auto const* name : {"X-Forwarded-For", "Forwarded", "X-Real-IP", "Via"})
        BOOST_TEST(browser.get("/", {{name, "127.0.0.1"}}).status == 403, name);
    BOOST_TEST(server.ok("status").at("this_machine_only").as_bool());

    server.ok("web.account.password", {{"name", "admin"}, {"password", "a better one"}});
    here = false;
    BOOST_TEST(browser.get("/").status == 200);
    BOOST_TEST(browser.get("/", {{"X-Forwarded-For", "127.0.0.1"}}).status == 200);
    BOOST_TEST(browser.login("admin", "a better one").status == 200);
    BOOST_TEST(!server.ok("status").at("this_machine_only").as_bool());
    BOOST_TEST(server.said("put it behind HTTPS"));
}

BOOST_AUTO_TEST_CASE(another_site_gets_nothing)
{
    Server server;
    server.set(setting::names.key, "cm.example.org");
    server.start();
    auto browser = server.logged_in();
    auto const cookie = browser.cookie;
    // Under the name of another site that now points here.
    for (auto const* host : {"evil.example", "evil.example:8090", "cm.example.org.evil.example"})
    {
        BOOST_TEST(browser.get("/", {{"Host", host}}).status == 421, host);
        BOOST_TEST(browser.login("admin", "cmangos", {{"Host", host}, {"Origin", std::format("http://{}", host)}}).status == 421, host);
        BOOST_TEST(LivePage(browser, {{"Host", host}, {"Origin", std::format("http://{}", host)}}).opening.status == 421, host);
    }
    BOOST_TEST(browser.get("/", {{"Host", ""}}).status == 421);
    BOOST_TEST(browser.get("/", {{"Host", "cm.example.org"}}).status == 200);
    // From its page, in the browser of someone who is logged in.
    for (auto const& other : {"http://evil.example", "null", ""})
    {
        BOOST_TEST(browser.send("POST", "/api/logout", "{}", {{"Origin", other}}).error() == "wrong_origin", other);
        BOOST_TEST(LivePage(browser, {{"Origin", other}}).opening.status == 403, other);
        BOOST_TEST(browser.login("admin", "cmangos", {{"Origin", other}}).status == 403, other);
    }
    // What a form can send.
    BOOST_TEST(browser.send("POST", "/api/logout", "{}", {{"X-CM-Request", ""}}).status == 403);
    BOOST_TEST(browser.login("admin", "cmangos", {{"X-CM-Request", ""}}).status == 403);
    BOOST_TEST(browser.send("POST", "/api/logout", "{}", {{"Content-Type", "text/plain"}}).status == 403);
    BOOST_TEST(browser.cookie == cookie);
    BOOST_TEST(browser.get("/api/session").json().at("name").as_string() == "admin"); // still in

    // On every reply: nothing runs that is not ours, nobody shows us in their page.
    for (auto const& reply : {browser.get("/"), browser.get("/nothing"), browser.get("/api/session"), LivePage{browser}.opening})
    {
        auto const policy = reply.header("content-security-policy");
        BOOST_TEST(policy.contains("default-src 'none'"), policy);
        BOOST_TEST(policy.contains("script-src 'self';"), policy);
        BOOST_TEST(policy.contains("frame-ancestors 'none'"), policy);
        BOOST_TEST(!policy.contains("unsafe"), policy);
        BOOST_TEST(reply.header("x-content-type-options") == "nosniff");
    }
    BOOST_TEST(browser.get("/api/session").header("cache-control") == "no-store");
    BOOST_TEST(browser.get("/assets/app-1.js").header("cache-control").contains("immutable"));
    BOOST_TEST(browser.login("admin", "a better one", {{"Host", "cm.example.org"}, {"Origin", "https://cm.example.org"}}).header("set-cookie").contains("; Secure"));
}

BOOST_AUTO_TEST_CASE(a_wrong_password_and_an_unknown_name_look_the_same)
{
    Server server{[](WebServiceOptions& options) { options.cost = {.log_n = 14, .r = 8, .p = 1}; }};
    server.start();
    auto browser = server.browser();
    std::string times; // for a failure
    // The time of the processor, not of the clock: the same work took 21 ms, then 70, on a machine that was too busy.
    auto const took = [&](std::string const& name) {
        auto const from = std::clock();
        auto const reply = browser.login(name, "not this one");
        BOOST_TEST(reply.status == 401);
        BOOST_TEST(reply.body == R"({"error":"wrong_name_or_password"})");
        auto const time = std::clock() - from;
        times += std::format("{} {} ms; ", name == "admin" ? "known" : "unknown", time * 1000 / CLOCKS_PER_SEC);
        return time;
    };
    // The quickest of each: the least disturbed one.
    auto known = std::numeric_limits<std::clock_t>::max();
    auto unknown = known;
    for (int i = 0; i < 3; ++i)
    {
        known = std::min(known, took("admin"));
        unknown = std::min(unknown, took("nobody\nadmin logged in\x1B[2J"));
    }
    BOOST_TEST((unknown * 2 > known), times);
    BOOST_TEST((known * 2 > unknown), times);
    // On one line of the log, whatever it was.
    auto const all = server.all_said();
    BOOST_TEST(all.contains("nobody\\nadmin logged in\\e"), all);
    BOOST_TEST(!all.contains("\nadmin logged in"), all);
}

BOOST_AUTO_TEST_CASE(passwords_are_tried_a_few_times_only)
{
    Server server;
    server.start();
    auto browser = server.browser();
    // Many at once count too.
    std::vector<std::future<int>> tries;
    tries.reserve(20);
    for (int i = 0; i < 20; ++i)
        tries.push_back(std::async(std::launch::async, [&server] { return server.browser().login("admin", "guess").status; }));
    int looked_at = 0;
    for (auto& one : tries)
        looked_at += one.get() == 401 ? 1 : 0;
    BOOST_TEST(looked_at == 8);
    auto const refused = browser.login("admin", "cmangos", {{"X-Forwarded-For", "10.1.2.3"}, {"Host", "localhost"}, {"Origin", "http://localhost"}});
    BOOST_TEST(refused.status == 403); // told to be someone else: not believed, and with this password, not let in
    auto const late = browser.login("admin", "cmangos");
    BOOST_TEST(late.status == 429);
    BOOST_TEST(late.header("retry-after") == "60");
    // The right word of someone else does not free this address by a header.
    server.ok("web.account.password", {{"name", "admin"}, {"password", "a better one"}});
    BOOST_TEST(browser.login("admin", "a better one", {{"X-Forwarded-For", "10.1.2.3"}}).status == 429);
}

// Who waits for an answer that is being made keeps their place.
BOOST_AUTO_TEST_CASE(an_answer_under_way_keeps_its_place)
{
    Server server{[](WebServiceOptions& options) {
        options.cost = {.log_n = 16, .r = 8, .p = 8}; // half a second
        options.limits.connections = 2;
    }};
    server.start();
    auto login = std::async(std::launch::async, [&] { return server.browser().login("admin", "cmangos").status; });
    std::this_thread::sleep_for(100ms);
    std::vector<std::unique_ptr<Wire>> silent;
    for (int i = 0; i < 4; ++i)
        silent.push_back(std::make_unique<Wire>(server.port));
    BOOST_TEST(silent.front()->is_open());
    BOOST_TEST(!silent.front()->more(10s));
    BOOST_TEST(login.get() == 200);
}

// Behind a proxy that is known, one visitor's wrong passwords and connections are not those of the others.
BOOST_AUTO_TEST_CASE(a_visitor_behind_the_proxy_does_not_keep_the_others_out)
{
    Server server{[](WebServiceOptions& options) { options.limits.per_address = 2; }};
    server.start();
    server.ok("web.account.password", {{"name", "admin"}, {"password", "a better one"}});
    auto browser = server.browser();
    auto const login = [&](std::string const& from, std::string const& password) {
        return browser.login("admin", password, {{"X-Forwarded-For", from}}).status;
    };
    server.ok("setting.set", {{"key", "web.proxies"}, {"value", "127.0.0.1"}});
    for (int i = 0; i < 9; ++i)
        BOOST_TEST(login("203.0.113.7", "guess") == (i < 8 ? 401 : 429));
    BOOST_TEST(login("198.51.100.1, 203.0.113.7", "guess") == 429); // what it says of itself changes nothing
    BOOST_TEST(login("203.0.113.8", "a better one") == 200);
    BOOST_TEST(server.said("admin logged in from 203.0.113.8"));
    std::vector<std::unique_ptr<Wire>> kept;
    for (int i = 0; i < 5; ++i)
        kept.push_back(std::make_unique<Wire>(server.port));
    BOOST_TEST(login("203.0.113.8", "a better one") == 200);
    kept.clear();
    // No longer a proxy: everyone is that address again.
    BOOST_TEST(server.ok("setting.set", {{"key", "web.proxies"}, {"value", "my-proxy"}}).as_object().contains("warnings"));
    BOOST_TEST(eventually([&] { return login("203.0.113.9", "guess") == 401; }));
    for (int i = 0; i < 7; ++i)
        BOOST_TEST(login("203.0.113.9", "guess") == 401);
    BOOST_TEST(login("203.0.113.8", "a better one") == 429);
}

// A proxy that is known, and adds nothing, does not pass for this machine.
BOOST_AUTO_TEST_CASE(a_known_proxy_does_not_open_the_first_password)
{
    Server server;
    server.start();
    BOOST_TEST(server.browser().login("admin", "cmangos").status == 200);
    server.ok("setting.set", {{"key", "web.proxies"}, {"value", "127.0.0.1"}});
    BOOST_TEST(server.browser().login("admin", "cmangos").status == 403);
}

BOOST_AUTO_TEST_CASE(the_tries_that_are_refused_do_not_fill_the_log)
{
    Server server{[](WebServiceOptions& options) { options.refused_said_every = 3s; }};
    server.start();
    auto browser = server.browser();
    auto const lines = [&] {
        auto const all = server.all_said();
        int out = 0;
        for (auto at = all.find("too many wrong passwords"); at != std::string::npos; at = all.find("too many wrong passwords", at + 1))
            ++out;
        return out;
    };
    auto const from = std::chrono::steady_clock::now();
    int refused = 0;
    for (int i = 0; i < 60; ++i)
        refused += browser.login("admin", "guess").status == 429 ? 1 : 0;
    BOOST_TEST(refused == 52);
    BOOST_TEST(server.said("too many wrong passwords from 127.0.0.1"));
    auto const most = 1 + ((std::chrono::steady_clock::now() - from) / 3s);
    BOOST_TEST(lines() <= most);
    // None is forgotten: the next line counts them.
    BOOST_TEST(eventually([&] { return browser.login("admin", "guess").status == 429 && lines() > most; }));
    BOOST_TEST(server.said("tries refused since the last line"));
}

// A page that is late: did its browser keep the connection to itself, or did we say nothing? The log tells.
BOOST_AUTO_TEST_CASE(the_log_tells_how_long_a_page_waited)
{
    Server server;
    server.start();
    auto browser = server.logged_in();
    auto const now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    {
        LivePage at_once{browser, {}, std::format("/ws?asked={}", now)};
        LivePage late{browser, {{"User-Agent", "Slow"}}, std::format("/ws?asked={}", now - 53'000)};
        LivePage mute{browser, {{"User-Agent", "Mute"}}, "/ws?asked=yesterday"};
        BOOST_REQUIRE(mute.opening.status == 101);
        BOOST_REQUIRE(at_once.text().has_value());
        BOOST_REQUIRE(late.text().has_value());
        BOOST_TEST(server.said(" was sent the state of the server, "));
    }
    BOOST_TEST(server.said(" is closed after "));
    BOOST_TEST(server.said(", Mute"));
    std::istringstream in{server.all_said()};
    std::size_t open = 0;
    for (std::string line; std::getline(in, line);)
        if (line.contains(" is open from "))
        {
            ++open;
            bool const slow = line.contains("Slow");
            BOOST_TEST(line.contains("warning") == slow, line);
            BOOST_TEST(line.contains(", 53") == slow, line);
            BOOST_TEST(line.contains("by the clock of its browser") == !line.contains("Mute"), line);
        }
    BOOST_TEST(open == 3U);
}

BOOST_AUTO_TEST_CASE(an_account_removed_or_changed_is_out_at_once)
{
    Server server;
    server.start();
    server.ok("web.account.add", {{"name", "Eve"}, {"password", "long enough"}});
    BOOST_TEST(server.refused("web.account.add", {{"name", "eve"}, {"password", "long enough"}}).starts_with("conflict"));
    BOOST_TEST(server.refused("web.account.add", {{"name", "a b"}, {"password", "long enough"}}).starts_with("invalid_argument"));
    BOOST_TEST(server.refused("web.account.add", {{"name", "bob"}, {"password", "cmangos"}}).contains("everybody knows"));
    BOOST_TEST(server.refused("web.account.password", {{"name", "nobody"}, {"password", "long enough"}}).starts_with("not_found"));
    BOOST_TEST(server.refused("web.account.password", {{"name", "eve"}, {"password", "short"}}).starts_with("invalid_argument"));

    auto eve = server.browser();
    BOOST_TEST_REQUIRE(eve.login("eve", "long enough").status == 200);
    auto admin = server.logged_in();
    LivePage of_eve{eve};
    LivePage of_admin{admin};
    BOOST_TEST_REQUIRE(of_eve.text().has_value());
    BOOST_TEST_REQUIRE(of_admin.text().has_value());

    server.ok("web.account.password", {{"name", "EVE"}, {"password", "another one"}});
    BOOST_TEST(eve.get("/api/session").json().at("name").is_null());
    BOOST_TEST(of_eve.wait_for_the_end() == 4001);
    BOOST_TEST(eve.login("eve", "long enough").status == 401);
    BOOST_TEST_REQUIRE(eve.login("eve", "another one").status == 200);
    LivePage again{eve};
    BOOST_TEST_REQUIRE(again.text().has_value());
    server.ok("web.account.remove", {{"name", "eve"}});
    BOOST_TEST(eve.get("/api/session").json().at("name").is_null());
    BOOST_TEST(LivePage{eve}.opening.status == 401);
    BOOST_TEST(again.wait_for_the_end() == 4001);
    BOOST_TEST(eve.login("eve", "another one").status == 401);

    // The others saw nothing.
    BOOST_TEST(of_admin.text().has_value());
    BOOST_TEST(admin.get("/api/session").json().at("name").as_string() == "admin");
    BOOST_TEST(server.refused("web.account.remove", {{"name", "admin"}}).contains("last one"));
    auto const listed = server.ok("web.account.list");
    BOOST_TEST(listed.at("accounts").as_array().size() == 1U);
    BOOST_TEST(!json::serialize(listed).contains("salt"));
    BOOST_TEST(!server.all_said().contains("long enough"));
    BOOST_TEST(admin.send("POST", "/api/logout", "{}").status == 200);
    BOOST_TEST(of_admin.wait_for_the_end() == 4001);
}

// Its password is being looked at while it changes: the old one opens nothing any more.
BOOST_AUTO_TEST_CASE(a_login_that_crosses_a_change_of_password_is_refused)
{
    Server server{[](WebServiceOptions& options) { options.cost = {.log_n = 16, .r = 8, .p = 8}; }}; // half a second each
    server.start();
    auto change = std::async(std::launch::async, [&] { return server.command("web.account.password", {{"name", "admin"}, {"password", "a better one"}}).has_value(); });
    // They come while the new password's key is made, are compared with the old one, and that ends after the change.
    std::this_thread::sleep_for(60ms);
    std::vector<std::future<Reply>> tries;
    std::vector<std::unique_ptr<Browser>> browsers;
    for (int i = 0; i < 3; ++i)
    {
        browsers.push_back(std::make_unique<Browser>(server.port));
        tries.push_back(std::async(std::launch::async, [&browser = *browsers.back()] { return browser.login("admin", "cmangos"); }));
    }
    // Meanwhile, the others are served.
    int served = 0;
    while (change.wait_for(0s) == std::future_status::timeout)
        served += server.browser().get("/api/session").status == 200 ? 1 : 0;
    BOOST_TEST(served >= 3);
    BOOST_TEST(change.get());
    for (auto& one : tries)
        (void)one.get(); // refused, or let in before the change and out with it
    for (auto const& one : browsers)
        BOOST_TEST(one->get("/api/session").json().at("name").is_null());
}

BOOST_AUTO_TEST_CASE(a_session_ends_with_its_time_even_if_nobody_asks)
{
    Server server;
    server.start();
    auto browser = server.logged_in();
    LivePage page{browser};
    BOOST_TEST_REQUIRE(page.text().has_value());
    server.now += 12 * 3600 + 1; // the page was open all this time: showing the map is not a use
    BOOST_TEST(page.wait_for_the_end() == 4001);
    BOOST_TEST(browser.get("/api/session").json().at("name").is_null());
}

// --- What it may ask for -----------------------------------------------------------------------------------------------------------

namespace
{

Reply ask_for(Browser& browser, std::string const& name, json::value const& args = json::object{})
{
    return browser.send("POST", "/api/order", json::serialize(json::object{{"name", name}, {"args", args}}));
}

} // namespace

BOOST_AUTO_TEST_CASE(an_order_reaches_its_service_and_its_answer_comes_back)
{
    Server server;
    Played supervisor{admin::Service::supervisor, server.dir, R"({"service":"login","state":"stopping"})"};
    Played login{admin::Service::login, server.dir, R"({"id":4,"name":"Ashwood"})"};
    server.start();
    auto browser = server.logged_in();
    auto const restarted = ask_for(browser, "service.restart", {{"service", "login"}});
    BOOST_TEST_REQUIRE(restarted.status == 200, restarted.body);
    BOOST_TEST(restarted.json().at("data").at("state").as_string() == "stopping");
    auto const made = ask_for(browser, "realm.create", {{"name", "Ashwood"}, {"max_players", 500}, {"online", true}});
    BOOST_TEST_REQUIRE(made.status == 200, made.body);
    BOOST_TEST(made.json().at("data").at("id").as_int64() == 4);
    BOOST_TEST(supervisor.orders() == std::vector<std::string>{R"(service.restart {"service":"login"})"}, boost::test_tools::per_element());
    BOOST_TEST(login.orders() == std::vector<std::string>{R"(realm.create {"name":"Ashwood","max_players":500,"online":true})"}, boost::test_tools::per_element());
    for (auto const* name : {"account.delete", "account.restore"})
        BOOST_TEST(ask_for(browser, name, {{"name", "ANN"}}).status == 200);
    BOOST_TEST(ask_for(browser, "account.erase", {{"name", "ANN"}, {"yes", true}}).status == 200);
    BOOST_TEST(ask_for(browser, "account.empty_trash", {{"yes", true}, {"count", 2}}).status == 200);
    BOOST_TEST(ask_for(browser, "account.delete", {{"name", "ANN"}, {"yes", true}}).error() == "invalid_argument");
    BOOST_TEST(ask_for(browser, "account.empty_trash", {{"yes", true}, {"name", "ANN"}}).error() == "invalid_argument");
    BOOST_TEST(login.orders().size() == 5U);
    BOOST_TEST(login.orders().back() == R"(account.empty_trash {"yes":true,"count":2})");
    BOOST_TEST(ask_for(browser, "rule.tables", {{"realm", "1"}}).status == 200);
    BOOST_TEST(ask_for(browser, "rule.rows", {{"table", "experience"}, {"row", "1/10"}, {"version", "tbc"}, {"realm", "1"}, {"changed", true}, {"limit", 5}, {"offset", 0}}).status == 200);
    BOOST_TEST(ask_for(browser, "rule.cell.set", {{"table", "experience"}, {"row", "1/10"}, {"column", "experience"}, {"value", "5000"}, {"realm", "1"}}).status == 200);
    BOOST_TEST(login.orders().back() == R"(rule.cell.set {"table":"experience","row":"1/10","column":"experience","value":"5000","realm":"1"})");
    BOOST_TEST(ask_for(browser, "rule.cell.reset", {{"table", "experience"}, {"row", "1/10"}, {"column", "experience"}, {"realm", "1"}}).status == 200);
    BOOST_TEST(ask_for(browser, "rule.rows", {{"table", "experience"}, {"value", "5000"}}).error() == "invalid_argument");
    BOOST_TEST(server.said("asks rule.cell.set"), server.all_said());
    // Who asked for it is written.
    BOOST_TEST(server.said("admin from 127.0.0.1 asks service.restart service=\"login\""), server.all_said());

    login.refuse();
    auto const refused = ask_for(browser, "realm.set", {{"realm", "4"}, {"state", "locked"}});
    BOOST_TEST(refused.status == 409);
    BOOST_TEST(refused.error() == "conflict");
    BOOST_TEST(refused.json().at("message").as_string() == "not now");
    BOOST_TEST(server.said("not now (conflict)"));
    // The rest of the page goes on.
    BOOST_TEST(browser.get("/api/session").json().at("name").as_string() == "admin");
}

BOOST_AUTO_TEST_CASE(nothing_else_sent_by_the_page_reaches_a_service)
{
    Server server;
    std::vector<std::unique_ptr<Played>> played;
    for (auto const service : {admin::Service::supervisor, admin::Service::login, admin::Service::store, admin::Service::social})
        played.push_back(std::make_unique<Played>(service, server.dir));
    server.start();
    auto browser = server.logged_in();
    // Whatever way one may think of, for each command there is.
    std::vector<std::string> commands{"service.database", "service.storage", "realm.delete", "rule.show",
        "char.delete", "char.rename", "char.resume", "guild.delete", "log.level", "log.follow", "setting.set", "status", "service", "", "service.restart ", "SERVICE.RESTART"};
    for (auto const& command : web_commands())
        commands.emplace_back(command.name);
    for (auto const& name : commands)
    {
        BOOST_TEST(ask_for(browser, name, {{"service", "login"}}).error() == "unknown_command", name);
        auto const body = json::serialize(json::object{{"op", "cmd"}, {"id", 1}, {"name", name}, {"args", json::object{}}, {"service", "supervisor"}});
        BOOST_TEST(browser.send("POST", "/api/order", body).status == 400);
        for (auto const* path : {"/api/cmd", "/api/command", "/api/service", "/ws", "/", "/api/session"})
            for (auto const* method : {"POST", "PUT", "DELETE"})
            {
                auto const status = browser.send(method, path, body, {{"Content-Length", std::to_string(body.size())}}).status;
                BOOST_TEST((status == 404 || status == 405), method << ' ' << path << ' ' << status);
            }
        LivePage page{browser};
        BOOST_TEST_REQUIRE(page.opening.status == 101);
        page.send_text(body.substr(0, 120));
        BOOST_TEST(page.wait_for_the_end() == 1008); // it is sent to, it says nothing
    }
    // An order there is, with more than it may have.
    BOOST_TEST(ask_for(browser, "realm.create", {{"name", "a"}, {"database", "/etc/passwd"}}).error() == "invalid_argument");
    BOOST_TEST(ask_for(browser, "realm.create", {{"name", "a"}, {"password", "x"}}).error() == "invalid_argument");
    BOOST_TEST(ask_for(browser, "char.erase", {{"realm", 1}, {"number", 1}, {"yes", true}, {"account", 1}}).error() == "invalid_argument");
    BOOST_TEST(ask_for(browser, "char.list", {{"realm", 1}, {"begins", "a"}}).error() == "invalid_argument");
    BOOST_TEST(ask_for(browser, "service.restart", {{"service", json::array{"login"}}}).error() == "invalid_argument");
    BOOST_TEST(ask_for(browser, "service.shutdown", {{"service", "login"}}).error() == "invalid_argument");
    BOOST_TEST(ask_for(browser, "service.stop", {{"service", "web"}}).error() == "invalid_argument"); // nobody could start it again from there
    BOOST_TEST(ask_for(browser, "service.stop", json::array{"login"}).error() == "bad_request");
    // From who is not logged in, or from another site.
    auto stranger = server.browser();
    BOOST_TEST(ask_for(stranger, "service.shutdown").error() == "not_logged_in");
    auto const shutdown = json::serialize(json::object{{"name", "service.shutdown"}, {"args", json::object{}}});
    BOOST_TEST(browser.send("POST", "/api/order", shutdown, {{"Origin", "http://elsewhere.example"}}).status == 403);
    BOOST_TEST(browser.send("POST", "/api/order", shutdown, {{"X-CM-Request", ""}}).status == 403);
    BOOST_TEST(browser.send("GET", "/api/order", shutdown).status == 404);
    {
        LivePage page{browser};
        BOOST_TEST_REQUIRE(page.text().has_value());
    }
    // The services were asked two things, which change nothing.
    std::set<std::string> asked;
    for (auto const& one : played)
        for (auto const& line : one->asked())
        {
            auto const request = json::parse(line);
            asked.insert(std::string{request.at("name").as_string()} + json::serialize(request.at("args")));
        }
    BOOST_TEST(asked == (std::set<std::string>{R"(log.follow{"level":"info"})", R"(status{"brief":true})"}), boost::test_tools::per_element());
    BOOST_TEST(!admin::find_command(admin::generic::commands, "status")->writes);
    BOOST_TEST(browser.get("/api/session").json().at("name").as_string() == "admin");
}

BOOST_AUTO_TEST_CASE(an_order_to_a_service_that_is_away_or_stuck_is_answered)
{
    Server server{[](WebServiceOptions& options) { options.order_patience = 300ms; }};
    Played login{admin::Service::login, server.dir};
    server.start();
    auto browser = server.logged_in();
    BOOST_TEST(ask_for(browser, "service.restart", {{"service", "login"}}).error() == "unavailable"); // no supervisor
    login.answer(false);
    auto const stuck = ask_for(browser, "realm.set", {{"realm", "1"}, {"online", false}});
    BOOST_TEST(stuck.status == 503);
    BOOST_TEST(stuck.error() == "no_answer");
    BOOST_TEST(browser.get("/api/session").status == 200);
}

BOOST_AUTO_TEST_CASE(a_few_orders_at_once_only)
{
    Server server;
    Played login{admin::Service::login, server.dir};
    server.start();
    auto browser = server.logged_in();
    login.answer(false);
    std::vector<std::future<int>> waiting;
    for (std::size_t i = 0; i < Orders::max_at_once; ++i)
        waiting.push_back(std::async(std::launch::async, [own = browser]() mutable { return ask_for(own, "realm.set", {{"realm", "1"}, {"online", false}}).status; }));
    BOOST_TEST_REQUIRE(eventually([&] { return login.orders().size() == Orders::max_at_once; }));
    BOOST_TEST(ask_for(browser, "realm.set", {{"realm", "1"}, {"online", false}}).error() == "unavailable");
    login.answer(true);
    for (auto& one : waiting)
        BOOST_TEST(one.get() == 200);
    BOOST_TEST(ask_for(browser, "realm.set", {{"realm", "1"}, {"online", false}}).status == 200); // room again
}

// Asked every two seconds by each page that is open there: the service is asked once for them all, and no session lasts by it.
BOOST_AUTO_TEST_CASE(what_pages_watch_is_asked_once_for_all)
{
    Server server{[](WebServiceOptions& options) { options.watch_period = 2s; }};
    Played map{admin::Service::map, server.dir, R"({"players":[{"id":1}],"total":1})"};
    server.start();
    auto browser = server.logged_in();
    map.answer(false);
    std::vector<std::future<Reply>> waiting;
    for (std::size_t i = 0; i < Orders::max_at_once + 4; ++i) // more than there may be orders
        waiting.push_back(std::async(std::launch::async, [own = browser]() mutable { return ask_for(own, "player.list", {{"realm", 1}, {"brief", true}}); }));
    BOOST_TEST_REQUIRE(eventually([&] { return !map.orders().empty(); }));
    std::this_thread::sleep_for(100ms);
    map.answer(true);
    for (auto& one : waiting)
    {
        auto const reply = one.get();
        BOOST_TEST(reply.status == 200);
        BOOST_TEST(reply.json().at("data").at("total").as_int64() == 1);
    }
    BOOST_TEST(ask_for(browser, "player.list", {{"realm", 1}, {"brief", true}}).status == 200); // just asked
    BOOST_TEST(map.orders() == std::vector<std::string>{R"(player.list {"realm":1,"brief":true})"}, boost::test_tools::per_element());
    // Another question is another one; half a period later, it is asked again.
    BOOST_TEST(ask_for(browser, "player.list", {{"realm", 2}, {"brief", true}}).status == 200);
    BOOST_TEST(map.orders().size() == 2U);
    std::this_thread::sleep_for(1100ms);
    map.refuse();
    auto const refused = ask_for(browser, "player.list", {{"realm", 1}, {"brief", true}});
    BOOST_TEST(refused.status == 409);
    BOOST_TEST(refused.error() == "conflict");
    BOOST_TEST(map.orders().size() == 3U);
    // Nothing of it in the log: it would be all there is.
    BOOST_TEST(!server.said("player.list"), server.all_said());

    BOOST_TEST(ask_for(browser, "player.list", {{"realm", 1}, {"limit", 5}}).error() == "invalid_argument");
    auto stranger = server.browser();
    BOOST_TEST(ask_for(stranger, "player.list", {{"realm", 1}, {"brief", true}}).status == 401);
    server.now += Sessions::idle_limit - 10;
    BOOST_TEST(ask_for(browser, "player.list", {{"realm", 1}, {"brief", true}}).status != 401);
    server.now += 20;
    BOOST_TEST(ask_for(browser, "player.list", {{"realm", 1}, {"brief", true}}).status == 401);
}

BOOST_AUTO_TEST_CASE(it_stops_while_pages_wait_for_what_they_watch)
{
    Server server;
    Played map{admin::Service::map, server.dir};
    server.start();
    auto browser = server.logged_in();
    map.answer(false);
    std::vector<std::future<int>> waiting;
    for (int i = 0; i < 3; ++i)
        waiting.push_back(std::async(std::launch::async, [own = browser]() mutable { return ask_for(own, "player.list", {{"realm", 1}}).status; }));
    BOOST_TEST_REQUIRE(eventually([&] { return !map.orders().empty(); }));
    auto const start = std::chrono::steady_clock::now();
    server.stop();
    BOOST_TEST((std::chrono::steady_clock::now() - start < 5s));
}

// It does not wait for the answer of an order to stop.
BOOST_AUTO_TEST_CASE(it_stops_with_an_order_under_way)
{
    Server server;
    Played login{admin::Service::login, server.dir};
    server.start();
    auto browser = server.logged_in();
    login.answer(false);
    auto waiting = std::async(std::launch::async, [&browser] { return ask_for(browser, "realm.set", {{"realm", "1"}, {"online", false}}).status; });
    BOOST_TEST_REQUIRE(eventually([&] { return !login.orders().empty(); }));
    auto const from = std::chrono::steady_clock::now();
    server.stop();
    BOOST_TEST((std::chrono::steady_clock::now() - from < 10s));
    BOOST_TEST(waiting.get() == 503); // told, not cut
}

// --- The accounts of the players ---------------------------------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(the_accounts_of_the_players_are_managed_without_their_passwords_being_written)
{
    Server server;
    Played login{admin::Service::login, server.dir, R"({"id":7,"name":"BOB"})"};
    server.start();
    auto browser = server.logged_in();
    BOOST_TEST(ask_for(browser, "account.create", {{"name", "bob"}, {"password", "hunter2\n"}, {"gm", 1}}).json().at("data").at("id").as_int64() == 7);
    BOOST_TEST(ask_for(browser, "account.password", {{"name", "bob"}, {"password", "s3same"}}).status == 200);
    BOOST_TEST(ask_for(browser, "account.set", {{"name", "bob"}, {"mute", "2h"}}).status == 200);
    BOOST_TEST(ask_for(browser, "account.totp", {{"name", "bob"}, {"enable", false}}).status == 200);
    BOOST_TEST(ask_for(browser, "ban.account", {{"name", "bob"}, {"duration", "3d"}, {"reason", "a\nb"}}).status == 200);
    BOOST_TEST(ask_for(browser, "ban.ip", {{"ip", "203.0.113.7"}, {"duration", "permanent"}}).status == 200);
    BOOST_TEST(ask_for(browser, "ban.lift", {{"kind", "account"}, {"target", "bob"}}).status == 200);
    BOOST_TEST(ask_for(browser, "account.list", {{"pattern", "bo"}, {"only", "banned"}, {"limit", 50}, {"offset", 0}}).status == 200);
    BOOST_TEST(ask_for(browser, "account.show", {{"name", "bob"}}).status == 200);
    BOOST_TEST(ask_for(browser, "ban.list", {{"kind", "ip"}}).status == 200);
    // As they were typed.
    BOOST_TEST(login.orders().front() == R"(account.create {"name":"bob","password":"hunter2\n","gm":1})");
    BOOST_TEST(login.orders().size() == 10U);

    // What would answer a secret, or change it unseen.
    for (auto const& args : {json::object{{"name", "bob"}, {"enable", true}}, json::object{{"name", "bob"}, {"enable", "on"}}, json::object{{"name", "bob"}}})
        BOOST_TEST(ask_for(browser, "account.totp", args).error() == "invalid_argument");
    BOOST_TEST(ask_for(browser, "account.set", {{"name", "bob"}, {"password", "x"}}).error() == "invalid_argument");
    login.refuse();
    BOOST_TEST(ask_for(browser, "account.password", {{"name", "bob"}, {"password", "0pensaid"}}).status == 409);
    BOOST_TEST(login.orders().size() == 11U);

    BOOST_TEST(server.said("asked account.password name=\"bob\" password=(not shown): not now"), server.all_said());
    BOOST_TEST(server.said("info    the page: admin from 127.0.0.1 asks ban.account name=\"bob\" duration=\"3d\" reason=\"a\\nb\""), server.all_said());
    BOOST_TEST(server.said("debug   the page: admin from 127.0.0.1 asks account.show name=\"bob\"")); // it changes nothing
    for (auto const* secret : {"hunter2", "s3same", "0pensaid"})
        BOOST_TEST(!server.all_said().contains(secret));
}

// --- The logs ----------------------------------------------------------------------------------------------------------------------

namespace
{

json::object lines_of(std::string_view process, std::vector<std::pair<std::string, std::string>> const& lines, int lost = 0)
{
    json::array out;
    for (auto const& [level, text] : lines)
        out.push_back(json::object{{"time_ms", 1'766'070'000'123}, {"level", level}, {"text", text}});
    return {{"process", process}, {"kind", "lines"}, {"lost", lost}, {"lines", std::move(out)}};
}

Reply logs_since(Browser& browser, json::object const& asked = {})
{
    return browser.send("POST", "/api/logs", json::serialize(asked));
}

// "login info text", one a line.
std::string told(json::value const& answer)
{
    std::string out;
    for (auto const& line : answer.at("lines").as_array())
        out += std::format("{} {} {}\n", std::string_view{line.at("from").as_string()}, std::string_view{line.at("level").as_string()},
            line.as_object().contains("missing") ? std::format("missing {}", line.at("missing").as_int64()) : std::string{line.at("text").as_string()});
    return out;
}

bool eventually_told(Browser& browser, std::string const& wanted)
{
    return eventually([&] { return told(logs_since(browser).json()) == wanted; }, 5s);
}

} // namespace

BOOST_AUTO_TEST_CASE(who_opens_the_logs_reads_what_came_before)
{
    Server server;
    Played supervisor{admin::Service::supervisor, server.dir};
    server.start();
    BOOST_TEST_REQUIRE(eventually([&] { return supervisor.followed() == std::vector<std::string>{"info"}; }));
    supervisor.tell(lines_of("login", {{"warning", "wrong password for \x1b[2J<b>EVE</b>\nstore: a line of its own"}, {"info", "é"}}));
    supervisor.tell(json::object{{"process", "store"}, {"kind", "unlinked"}});
    supervisor.tell(lines_of("store", {{"info", "back"}}, 3));
    auto stranger = server.browser();
    BOOST_TEST(logs_since(stranger).status == 401);
    auto browser = server.logged_in();
    // What a stranger typed is one line, and text.
    BOOST_TEST(eventually_told(browser, "login warning wrong password for \\e[2J<b>EVE</b>\\nstore: a line of its own\nlogin info é\nstore warning missing 3\nstore info back\n"),
        logs_since(browser).body);
    auto const first = logs_since(browser).json();
    BOOST_TEST(first.at("following").as_bool());
    BOOST_TEST(!first.at("more").as_bool());
    BOOST_TEST(first.at("lines").at(0).at("at").as_int64() == 1'766'070'000'123);

    // Then only what is new.
    json::object since{{"run", first.at("run")}, {"after", first.at("next")}};
    BOOST_TEST(told(logs_since(browser, since).json()).empty());
    supervisor.tell(lines_of("social", {{"error", "new"}}));
    BOOST_TEST(eventually([&] { return told(logs_since(browser, since).json()) == "social error new\n"; }, 5s));
    BOOST_TEST(!logs_since(browser, since).json().at("lost").as_bool());
    // The numbers of another run of this service mean nothing.
    since["run"] = first.at("run").as_int64() - 1;
    BOOST_TEST(logs_since(browser, since).json().at("lines").as_array().size() == 5U);
    for (auto const* wrong : {R"({"after":"1"})", R"({"all":true})", "[]", "", R"({"detail":1})"})
        BOOST_TEST(browser.send("POST", "/api/logs", wrong).status == 400);
    BOOST_TEST(logs_since(browser, {{"run", first.at("run")}, {"after", -5}}).json().at("lines").as_array().size() == 5U);
}

BOOST_AUTO_TEST_CASE(the_finer_lines_come_while_somebody_reads_them)
{
    Server server{[](WebServiceOptions& options) { options.logs_detail_for = 3s; }};
    Played supervisor{admin::Service::supervisor, server.dir};
    server.start();
    auto browser = server.logged_in();
    BOOST_TEST_REQUIRE(eventually([&] { return logs_since(browser).json().at("following").as_bool(); }));
    (void)logs_since(browser, {{"detail", true}});
    using Levels = std::vector<std::string>;
    BOOST_TEST_REQUIRE(eventually([&] { return supervisor.followed() == Levels{"info", "debug", "over"}; }));
    supervisor.tell(lines_of("login", {{"debug", "fine"}, {"info", "plain"}, {"detail", "fine too"}}));
    BOOST_TEST(eventually([&] { return told(logs_since(browser, {{"detail", true}}).json()) == "login debug fine\nlogin info plain\nlogin detail fine too\n"; }, 5s));
    BOOST_TEST(told(logs_since(browser).json()) == "login info plain\n");
    BOOST_TEST(supervisor.followed().size() == 3U); // asked for once, however many times it is read
    BOOST_TEST(eventually([&] { return supervisor.followed() == Levels{"info", "debug", "over", "info", "over"}; }));
}

// The supervisor is asked for the finer lines while it writes some: each of them comes, once.
BOOST_AUTO_TEST_CASE(no_line_is_missed_nor_told_twice_when_the_finer_ones_are_asked_for)
{
    Server server{[](WebServiceOptions& options) { options.logs_detail_for = 300ms; }};
    Played supervisor{admin::Service::supervisor, server.dir};
    server.start();
    auto browser = server.logged_in();
    BOOST_TEST_REQUIRE(eventually([&] { return logs_since(browser).json().at("following").as_bool(); }));
    // Three times asked for, three times no longer.
    std::string wanted;
    std::vector<std::pair<json::value, json::value>> events;
    for (int i = 1; i <= 6; ++i)
    {
        events.emplace_back(lines_of("login", {{"info", std::format("before {}", i)}}), lines_of("login", {{"info", std::format("after {}", i)}}));
        wanted += std::format("login info before {0}\nlogin info after {0}\n", i);
    }
    supervisor.tell_around_the_next(std::move(events));
    for (std::size_t i = 1; i <= 3; ++i)
    {
        (void)logs_since(browser, {{"detail", true}});
        BOOST_TEST_REQUIRE(eventually([&] { return supervisor.followed().size() == 1 + (i * 4); }));
    }
    supervisor.tell(lines_of("login", {{"info", "end"}}));
    BOOST_TEST(eventually_told(browser, wanted + "login info end\n"), logs_since(browser).body);
}

BOOST_AUTO_TEST_CASE(the_logs_kept_are_bounded_and_what_is_gone_is_said)
{
    Server server;
    Played supervisor{admin::Service::supervisor, server.dir};
    server.start();
    auto browser = server.logged_in();
    BOOST_TEST_REQUIRE(eventually([&] { return !supervisor.followed().empty(); }));
    supervisor.tell(lines_of("login", {{"info", "0"}, {"info", std::string(5000, 'x') }}));
    json::value first;
    BOOST_TEST_REQUIRE(eventually([&] {
        first = logs_since(browser).json();
        return first.at("lines").as_array().size() == 2U;
    }));
    BOOST_TEST(first.at("lines").at(1).at("text").as_string().size() == 4096U);
    // Finer ones never push the others out.
    std::vector<std::pair<std::string, std::string>> many(500, {"debug", "d"});
    for (int i = 0; i < 6; ++i)
        supervisor.tell(lines_of("login", many));
    supervisor.tell(lines_of("login", {{"info", "after"}}));
    BOOST_TEST_REQUIRE(eventually([&] { return logs_since(browser).json().at("lines").as_array().size() == 3U; }));
    BOOST_TEST(!logs_since(browser, {{"run", first.at("run")}, {"after", 1}}).json().at("lost").as_bool());
    BOOST_TEST(logs_since(browser, {{"run", first.at("run")}, {"after", 1}, {"detail", true}}).json().at("lost").as_bool());

    std::ranges::fill(many, std::pair<std::string, std::string>{"info", "i"});
    for (int i = 0; i < 6; ++i)
        supervisor.tell(lines_of("login", many));
    // By pieces, each line once.
    BOOST_TEST_REQUIRE(eventually([&] { return logs_since(browser, {{"run", first.at("run")}, {"after", 1}}).json().at("lost").as_bool(); }));
    supervisor.tell(lines_of("login", {{"info", "end"}}));
    auto const all = first.at("next").as_int64() + 6 * 500 * 2 + 1 + 1; // the last line has this number: nothing comes any more
    BOOST_TEST_REQUIRE(eventually([&] { return logs_since(browser, {{"run", first.at("run")}, {"after", all - 1}}).json().at("next").as_int64() == all; }));
    std::size_t read = 0;
    BOOST_TEST_REQUIRE(eventually([&] {
        json::object asked;
        read = 0;
        std::int64_t last = 0;
        for (;;)
        {
            auto const answer = logs_since(browser, asked).json();
            auto const& lines = answer.at("lines").as_array();
            BOOST_TEST_REQUIRE(lines.size() <= 1000U);
            for (auto const& line : lines)
            {
                BOOST_TEST_REQUIRE(line.at("n").as_int64() > last);
                last = line.at("n").as_int64();
            }
            read += lines.size();
            if (!answer.at("more").as_bool())
                return lines.back().at("text").as_string() == "end";
            asked = {{"run", answer.at("run")}, {"after", answer.at("next")}};
        }
    }));
    BOOST_TEST(read == 2000U);
}

BOOST_AUTO_TEST_CASE(the_logs_are_followed_again_when_the_supervisor_comes_back)
{
    Server server{[](WebServiceOptions& options) { options.logs_retry = 50ms; }};
    server.start();
    auto browser = server.logged_in();
    BOOST_TEST(!logs_since(browser).json().at("following").as_bool()); // nobody there yet
    Played supervisor{admin::Service::supervisor, server.dir};
    BOOST_TEST_REQUIRE(eventually([&] { return logs_since(browser).json().at("following").as_bool(); }));
    supervisor.tell(lines_of("login", {{"info", "one"}}));
    BOOST_TEST_REQUIRE(eventually_told(browser, "login info one\n"));
    supervisor.hang_up();
    BOOST_TEST_REQUIRE(eventually([&] { return supervisor.followed().size() == 2U; }));
    supervisor.tell(lines_of("login", {{"info", "two"}}));
    BOOST_TEST(eventually_told(browser, "login info one\nlogin info two\n"));
}

// A page left open on the logs asks for them all day long.
BOOST_AUTO_TEST_CASE(to_read_the_logs_does_not_keep_a_session)
{
    Server server;
    server.start();
    auto browser = server.logged_in();
    server.now += Sessions::idle_limit - 10;
    BOOST_TEST(logs_since(browser).status == 200);
    server.now += 20;
    BOOST_TEST(logs_since(browser).status == 401);
}

// --- The data of the game -----------------------------------------------------------------------------------------------------------

// What it answers is in the tests of web/gamedata: here, who may ask, and what is said without the files.
BOOST_AUTO_TEST_CASE(the_data_of_the_game_are_for_who_is_logged_in)
{
    Server server;
    server.start();
    auto const icons = server.dir / "client" / "wotlk" / "icons";
    fs::create_directories(icons);
    std::string const png = "\x89PNG\r\n\x1a\n and the rest";
    std::ofstream{icons / "spell_ember.png", std::ios::binary} << png;
    std::ofstream{icons / "notes.txt", std::ios::binary} << "no";

    auto stranger = server.browser();
    BOOST_TEST(stranger.get("/game/wotlk/icons/spell_ember.png").status == 401);
    BOOST_TEST(stranger.send("POST", "/api/game", R"({"what":"state"})").status == 401);
    auto browser = server.logged_in();
    BOOST_TEST(browser.send("POST", "/api/game", R"({"what":"state"})", {{"X-CM-Request", "0"}}).status == 403);
    auto const picture = browser.get("/game/wotlk/icons/spell_ember.png");
    BOOST_TEST(picture.status == 200);
    BOOST_TEST(picture.body == png);
    BOOST_TEST(picture.header("content-type") == "image/png");
    BOOST_TEST(picture.header("cache-control").starts_with("private")); // no cache in between keeps it
    for (auto const* path : {"/game/", "/game/wotlk/icons/notes.txt", "/game/wotlk/icons/none.png", "/game/wotlk/icons/../../../../web.db", "/game/../web.db"})
        BOOST_TEST(browser.get(path).status == 404, path);

    // Without client.db, the page is told what to type; nothing is run.
    auto const state = browser.send("POST", "/api/game", R"({"what":"state"})");
    BOOST_TEST(state.status == 200);
    BOOST_TEST(state.json().at("versions").at(2).at("command").as_string().starts_with("cm_extract --client "));
    auto const refused = browser.send("POST", "/api/game", R"({"what":"list","version":"wotlk","kind":"spells"})");
    BOOST_TEST(refused.status == 409);
    BOOST_TEST(refused.error() == "no_data");
    for (auto const* wrong : {"", "[]", "4", R"({"what":"nothing","version":"wotlk"})", R"({"what":{"a":{"b":{}}}})"})
        BOOST_TEST(browser.send("POST", "/api/game", wrong).status >= 400, wrong);
}

// --- What the services say ---------------------------------------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(a_service_that_is_silent_or_away_does_not_hide_the_others)
{
    Server server;
    Played login{admin::Service::login, server.dir, R"({"pid":7,"state":"ready","uptime":5})"};
    auto store = std::make_unique<Played>(admin::Service::store, server.dir);
    server.start();
    std::this_thread::sleep_for(300ms);
    BOOST_TEST(login.asked().empty()); // nobody looks: nobody is asked

    auto browser = server.logged_in();
    LivePage page{browser};
    auto map = page.map_where([](json::object const& one) { return answer_of(one, "login") == "fresh" && answer_of(one, "store") == "fresh"; });
    BOOST_TEST_REQUIRE(map.has_value());
    BOOST_TEST(answer_of(*map, "social") == "away");
    BOOST_TEST(map->at("supervisor").at("answer").as_string() == "away");
    BOOST_TEST(answer_of(*map, "web") == "fresh"); // itself, asked like the others

    // Stuck: the others go on, and it is asked once only, on one connection, however long it lasts.
    login.answer(false);
    BOOST_TEST_REQUIRE(page.map_where([](json::object const& one) { return answer_of(one, "login") == "silent"; }).has_value());
    auto const asked = login.asked().size();
    auto const of_store = store->asked().size();
    BOOST_TEST_REQUIRE(eventually([&] { (void)page.text(); return store->asked().size() > of_store + 5; }));
    BOOST_TEST(login.asked().size() <= asked + 1);
    BOOST_TEST(login.connections() == 1);
    auto const later = page.map_where([](json::object const&) { return true; });
    BOOST_TEST(answer_of(*later, "login") == "silent");
    BOOST_TEST(answer_of(*later, "store") == "fresh");
    login.answer(true);
    BOOST_TEST(page.map_where([](json::object const& one) { return answer_of(one, "login") == "fresh"; }).has_value());

    // Ended, then back.
    store.reset();
    BOOST_TEST(page.map_where([](json::object const& one) { return answer_of(one, "store") == "away"; }).has_value());
    fs::remove(admin::socket_path(server.dir, admin::Service::store));
    store = std::make_unique<Played>(admin::Service::store, server.dir);
    BOOST_TEST(page.map_where([](json::object const& one) { return answer_of(one, "store") == "fresh"; }).has_value());

    // One round for all the pages, not one for each.
    std::vector<std::unique_ptr<LivePage>> pages;
    pages.reserve(8);
    for (int i = 0; i < 8; ++i)
        pages.push_back(std::make_unique<LivePage>(browser));
    BOOST_TEST_REQUIRE(pages.back()->text().has_value());
    auto const before = store->asked().size();
    std::this_thread::sleep_for(1s);
    BOOST_TEST(store->asked().size() - before <= 11U);
}

// --- What it withstands -----------------------------------------------------------------------------------------------------------

// Many realms: a message in several frames.
BOOST_AUTO_TEST_CASE(a_large_map_comes_whole)
{
    json::array realms;
    for (int i = 1; i <= 200; ++i)
        realms.push_back(json::object{{"realm", i}, {"name", std::format("Realm {}", i)}, {"address", "127.0.0.1:8085"}, {"open", true}});
    Server server;
    Played const login{admin::Service::login, server.dir, json::serialize(json::object{{"pid", 7}, {"state", "ready"}, {"realms", realms}})};
    server.start();
    auto const browser = server.logged_in();
    LivePage page{browser};
    auto const map = page.map_where([](json::object const& one) { return answer_of(one, "login") == "fresh"; });
    BOOST_TEST_REQUIRE(map.has_value());
    BOOST_TEST(map->at("realms").as_array().size() == 200U);
}

BOOST_AUTO_TEST_CASE(what_comes_is_bounded)
{
    Server server{[](WebServiceOptions& options) {
        options.limits.request = 500ms;
        options.limits.per_address = 6;
    }};
    server.start();
    auto browser = server.browser();
    BOOST_TEST(browser.get("/", {{"X-Long", std::string(20'000, 'x')}}).status == 0); // cut
    BOOST_TEST(browser.send("POST", "/api/login", std::string(5'000, ' ')).status == 413);
    for (auto const* body : {"", "[]", "{", R"({"name":"admin"})", R"({"name":1,"password":"x"})", R"({"name":"admin","password":"cmangos","more":"x"})"})
        BOOST_TEST(browser.send("POST", "/api/login", body).status == 400, body);
    for (auto const* path : {"/../web.db", "/%2e%2e/web.db", "/assets/../index.html", "/web.db", "//index.html", "/assets"})
    {
        auto const asked = std::chrono::steady_clock::now();
        auto const reply = browser.get(path);
        BOOST_TEST(reply.status == 404, path << ": " << reply.status << ' ' << reply.body << " after "
                                             << std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - asked).count()
                                             << " ms; the log: " << server.all_said());
    }

    // Those that say nothing, or a little at a time, are cut, and leave their place to the others.
    std::vector<std::unique_ptr<Wire>> silent;
    silent.reserve(6);
    for (int i = 0; i < 6; ++i)
        silent.push_back(std::make_unique<Wire>(server.port));
    silent.front()->send("GET / HTTP/1.1\r\n");
    std::this_thread::sleep_for(300ms);
    silent.front()->send("Host: a\r\n");
    BOOST_TEST(!silent.front()->more(5s));
    BOOST_TEST(silent.front()->ended());
    BOOST_TEST(eventually([&] { return browser.get("/").status == 200; }));

    // Not HTTP at all.
    Wire noise{server.port};
    noise.send(std::string("\x16\x03\x01\x02\x00\x01\x00\x01\xfc\x03\x03", 11));
    BOOST_TEST(!noise.more(5s));
    BOOST_TEST(browser.get("/").status == 200);
}

// Nobody can take all the places: one address has a few only.
BOOST_AUTO_TEST_CASE(the_connections_of_an_address_are_counted)
{
    Server server{[&](WebServiceOptions& options) {
        options.limits.request = 60s;
        options.limits.per_address = 3;
    }};
    server.start();
    std::vector<std::unique_ptr<Wire>> silent;
    for (int i = 0; i < 3; ++i)
        silent.push_back(std::make_unique<Wire>(server.port));
    Wire late{server.port};
    BOOST_TEST(!late.more(10s));
    BOOST_TEST(late.ended()); // at once, long before its time is over
    BOOST_TEST(!silent.front()->more(100ms));
    BOOST_TEST(!silent.front()->ended());
    silent.pop_back();
    BOOST_TEST(eventually([&] { return server.browser().get("/api/session").status == 200; }));
}

// All of them together have no more than there are; and those that only hold a place lose it to who comes. A page that is open does not.
BOOST_AUTO_TEST_CASE(those_who_say_nothing_give_their_place)
{
    Server server{[&](WebServiceOptions& options) {
        options.limits.request = 60s;
        options.limits.connections = 4;
    }};
    server.start();
    auto browser = server.logged_in();
    LivePage page{browser};
    BOOST_TEST_REQUIRE(page.opening.status == 101);
    std::vector<std::unique_ptr<Wire>> silent;
    for (int i = 0; i < 3; ++i)
        silent.push_back(std::make_unique<Wire>(server.port));
    BOOST_TEST(browser.get("/api/session").status == 200); // at once
    BOOST_TEST(!silent.front()->more(10s));
    BOOST_TEST(silent.front()->ended());
    BOOST_TEST(!silent.back()->more(100ms));
    BOOST_TEST(!silent.back()->ended());
    for (int i = 0; i < 10; ++i)
        BOOST_TEST(browser.get("/api/session").status == 200);
    BOOST_TEST(page.text().has_value());
    BOOST_TEST(!page.close_code.has_value());
}

// The messages for a page that does not read do not pile up: it finds the latest one.
BOOST_AUTO_TEST_CASE(a_page_that_does_not_read_misses_messages)
{
    asio::io_context io{1};
    log::Log log;
    std::atomic<int> pages{0};
    HttpServer server{io, log, {.answer = [](HttpRequest) -> asio::awaitable<HttpReply> { co_return HttpReply{}; },
                                   .admit = [](HttpRequest const&) -> cm::expected<HttpServer::Owner, HttpReply> { return HttpServer::Owner{}; },
                                   .on_pages = [&](std::size_t now) { pages = static_cast<int>(now); }}};
    auto const port = link::test::pick_port();
    BOOST_REQUIRE(server.listen("127.0.0.1", port).has_value());
    std::thread thread{[&] { io.run(); }};
    {
        LivePage page{Browser{port}};
        BOOST_TEST_REQUIRE(page.opening.status == 101);
        BOOST_TEST_REQUIRE(eventually([&] { return pages == 1; }));
        constexpr int sent = 100;
        for (int i = 1; i <= sent; ++i)
        {
            asio::post(io, [&server, i] { server.send(std::to_string(i) + std::string(std::size_t{1} << 20U, ' ')); });
            std::this_thread::sleep_for(2ms);
        }
        int got = 0;
        int last = 0;
        while (last != sent)
        {
            auto const message = page.text();
            BOOST_REQUIRE(message.has_value());
            auto const number = std::stoi(*message);
            BOOST_TEST(number > last);
            last = number;
            ++got;
        }
        BOOST_TEST(got < sent / 2);
        asio::post(io, [&] { server.stop(); });
        BOOST_TEST(page.wait_for_the_end() == 1001);
    }
    thread.join();
}

BOOST_AUTO_TEST_CASE(it_stops_at_once_and_tells_its_pages)
{
    Server server;
    server.start();
    auto browser = server.logged_in();
    LivePage page{browser};
    BOOST_TEST_REQUIRE(page.text().has_value());
    Wire idle{server.port};
    auto const from = std::chrono::steady_clock::now();
    auto told = std::async(std::launch::async, [&] { return page.wait_for_the_end(); });
    server.stop(); // though this page never says goodbye back
    BOOST_TEST((std::chrono::steady_clock::now() - from < 5s));
    BOOST_TEST(told.get() == 1001);
}

// --- Its port, its files -----------------------------------------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(a_port_in_use_is_tried_again_and_changed_by_a_setting)
{
    Server server;
    asio::io_context io;
    auto taken = std::make_unique<asio::ip::tcp::acceptor>(io, asio::ip::tcp::endpoint{asio::ip::address_v4::loopback(), server.port}, false);
    server.start(); // it is up, and says why nobody can come
    {
        std::lock_guard const lock{server.mutex};
        BOOST_TEST(server.listening.back().contains(std::to_string(server.port)));
    }
    BOOST_TEST(server.ok("status").as_object().contains("not_listening"));
    taken.reset();
    BOOST_TEST(eventually([&] { return server.browser().get("/api/session").status == 200; }));

    auto const before = server.port;
    server.port = link::test::pick_port();
    server.ok("setting.set", {{"key", "web.port"}, {"value", std::to_string(server.port)}});
    BOOST_TEST(server.browser().get("/api/session").status == 200);
    BOOST_TEST(!Wire{before}.is_open());
    BOOST_TEST(json::serialize(server.ok("setting.set", {{"key", "web.address"}, {"value", "not an address"}})).contains("is not an address"));
    server.ok("setting.reset", {{"key", "web.address"}});
    BOOST_TEST(server.browser().get("/api/session").status == 200);
    BOOST_TEST(server.refused("setting.set", {{"key", "web.port"}, {"value", "0"}}).starts_with("invalid_argument"));
}

BOOST_AUTO_TEST_CASE(a_page_that_is_not_built_is_said_and_found_once_it_is)
{
    Server server;
    fs::remove(server.dir / "web" / "index.html");
    server.start();
    auto browser = server.browser();
    BOOST_TEST_REQUIRE(eventually([&] { return server.said("the page is not built"); }));
    auto const missing = browser.get("/");
    BOOST_TEST(missing.status == 503);
    BOOST_TEST(missing.body.contains("beside the program"));
    BOOST_TEST(!missing.body.contains(server.dir.string())); // the log says where
    BOOST_TEST(!server.ok("status").at("page_built").as_bool());
    std::ofstream{server.dir / "web" / "index.html"} << "built";
    BOOST_TEST(eventually([&] { return browser.get("/").body == "built"; }));
    fs::create_directories(server.dir / "other");
    std::ofstream{server.dir / "other" / "index.html"} << "another";
    server.ok("setting.set", {{"key", "web.pages"}, {"value", "other"}});
    BOOST_TEST(eventually([&] { return browser.get("/").body == "another"; }));
}

BOOST_AUTO_TEST_CASE(every_command_is_answered)
{
    Server server;
    server.start();
    for (auto const& command : web_commands())
    {
        auto const result = server.command(std::string{command.name});
        BOOST_TEST((result || result.error().code != admin::code::unknown_command), command.name);
    }
    auto const status = server.ok("status", {{"brief", true}});
    BOOST_TEST(status.at("database").at("engine").as_string() == "SQLite");
    BOOST_TEST(status.at("writer").at("health").as_string() == "healthy");
}
