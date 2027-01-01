// SPDX-License-Identifier: MIT
// The login service as it runs, in this process: game clients on its port, an administrator on its socket, its database on a real
// file. The accounts and the realms are made by the commands, as an administrator makes them.
#define BOOST_TEST_MODULE cm_login_service
#include <boost/test/included/unit_test.hpp>

#include <cm/test/Parts.h>

#include "Wire.h"
#include "login/db/Database.h"
#include "login/db/Settings.h"
#include "login/protocol/SessionProof.h"
#include "login/server/LoginService.h"

#include <cm/admin/Client.h>
#include <cm/crypto/Totp.h>
#include <cm/link/Reconnector.h>
#include <cm/link/Tls.h>
#include <cm/link/PeerAuthority.h>
#include <cm/link/ServerPort.h>
#include <cm/link/msg/Session.h>
#include <cm/link/msg/StoreCentre.h>
#include <cm/link/test/Ports.h>
#include <cm/log/Log.h>
#include <cm/store/Database.h>
#include <cm/store/Vfs.h>
#include <cm/test/Lazy.h>
#include <cm/test/TempDir.h>

#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/post.hpp>
#include <boost/json/serialize.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <ctime>
#include <filesystem>
#include <format>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace cm::login;
using namespace cm::login::test;
namespace fs = std::filesystem;
namespace json = boost::json;
namespace vfs = cm::store::vfs;

namespace
{

constexpr std::array<std::uint16_t, 3> clients{5875, 8606, 12340}; // 1.12.1, 2.4.3, 3.3.5a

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

class Server
{
public:
    explicit Server(std::map<std::string, std::string> const& settings = {}, std::function<void(LoginServiceOptions&)> const& change = {})
    {
        m_log.add_function({.level = cm::log::Level::debug, .call = [this](cm::log::Level, std::string_view line) {
                                std::lock_guard const lock{m_mutex};
                                m_lines += line;
                            }});
        auto db = db::open_database(place(), "test", 0);
        BOOST_REQUIRE_MESSAGE(db, (db ? std::string{} : cm::store::describe(db.error())));
        auto stored = db::load_settings(db->db);
        BOOST_REQUIRE(stored.has_value());
        auto all = settings;
        all.try_emplace("login.address", "127.0.0.1");
        all.try_emplace("login.port", std::to_string(cm::link::test::pick_port()));
        for (auto const& [key, value] : all)
            BOOST_REQUIRE(stored->set(db->db, key, value, 0));
        m_change = change;
    }
    ~Server() { stop(); }
    Server(Server const&) = delete;
    Server& operator=(Server const&) = delete;

    [[nodiscard]] std::string open()
    {
        LoginServiceOptions options;
        options.data_dir = m_dir;
        options.database = place();
        options.log = &m_log;
        options.beat = 20ms; // the tests wait for what it sees
        if (m_change)
            m_change(options);
        auto opened = LoginService::open(std::move(options));
        if (!opened)
            return opened.error();
        m_service = std::move(*opened);
        m_thread = std::thread{[this] { m_service->run(); }};
        return {};
    }
    Server& start()
    {
        auto const why = open();
        BOOST_REQUIRE_MESSAGE(why.empty(), why);
        return *this;
    }
    void stop()
    {
        if (!m_service)
            return;
        m_service->stop();
        m_thread.join();
        m_service.reset();
    }

    [[nodiscard]] fs::path dir() const { return m_dir.path(); }
    [[nodiscard]] fs::path place() const { return m_dir / "login.db"; }
    [[nodiscard]] LoginService& service() { return *m_service; }
    [[nodiscard]] std::uint16_t port() const { return m_service->endpoint().port(); }
    // All that was said until now: each output of a log writes on a thread of its own.
    [[nodiscard]] std::string log()
    {
        (void)m_log.flush();
        std::lock_guard const lock{m_mutex};
        return m_lines;
    }

    cm::admin::Result command(std::string const& name, json::object args = {}, std::chrono::milliseconds timeout = 30s) const
    {
        auto const answer = cm::admin::ask(m_dir, cm::admin::Service::login, {1, name, std::move(args)}, timeout);
        if (!answer)
            return cm::unexpected(cm::admin::ApiError{"no_answer", answer.error()});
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
    void account(std::string const& name, json::object more = {}) const
    {
        more["name"] = name;
        more["password"] = name;
        ok("account.create", std::move(more));
    }
    // How far this client gets.
    TcpLogin login(std::uint16_t build, std::string const& name, std::string const& password, ProofOptions const& options = {},
        std::string const& from = {}) const
    {
        static std::uint64_t seed = 0;
        Wire wire{port(), from};
        TestClient client{build, name, password, ++seed};
        auto out = tcp_login(wire, client, options);
        m_in = out.in(client);
        return out;
    }
    [[nodiscard]] bool gets_in(std::uint16_t build, std::string const& name, std::string const& password, ProofOptions const& options = {}) const
    {
        (void)login(build, name, password, options);
        return m_in;
    }
    [[nodiscard]] AuthResult answer(std::string const& name, std::string const& password, std::uint16_t build = 12340) const
    {
        auto const said = login(build, name, password).answer();
        BOOST_REQUIRE(said.has_value());
        return *said;
    }

    // Read beside the service, which goes on writing.
    [[nodiscard]] std::int64_t value(std::string_view sql) const
    {
        auto db = cm::store::Database::open(place(), {.create = false});
        BOOST_REQUIRE(db.has_value());
        return db->scalar_int64(sql).value_or(std::nullopt).value_or(-1);
    }
    [[nodiscard]] bool becomes(std::string_view sql, std::int64_t wanted) const
    {
        return eventually([&] { return value(sql) == wanted; });
    }

private:
    cm::test::TempDir m_dir{"cm_login_service"};
    std::mutex m_mutex;
    std::string m_lines;
    cm::log::Log m_log;
    std::function<void(LoginServiceOptions&)> m_change;
    std::unique_ptr<LoginService> m_service; // before the log it writes in
    std::thread m_thread;
    mutable bool m_in = false;
};

ParsedRealm const* find(ParsedRealmList const& list, std::string_view name)
{
    auto const at = std::ranges::find(list.realms, name, &ParsedRealm::name);
    return at == list.realms.end() ? nullptr : &*at;
}

bool online(ParsedRealm const* realm)
{
    return realm != nullptr && (realm->flags & realm_flag::offline) == 0;
}

std::string code_now(std::string_view secret, std::int64_t steps = 0)
{
    auto const key = cm::crypto::base32_decode(secret);
    BOOST_REQUIRE(key.has_value());
    auto const code = cm::crypto::totp(*key, static_cast<std::int64_t>(std::time(nullptr)) + steps * 30);
    BOOST_REQUIRE(code.has_value());
    return cm::crypto::format_code(*code);
}

ParsedRealmList realms_of(Server const& server, std::uint16_t build, std::string const& name)
{
    Wire wire{server.port()};
    TestClient client{build, name, name, 77};
    BOOST_REQUIRE(tcp_login(wire, client).in(client));
    auto const list = realm_list(wire, client);
    BOOST_REQUIRE(list.has_value());
    return *list;
}

} // namespace

BOOST_AUTO_TEST_SUITE(players)

// A new server, nothing set: one account, one realm for each game version; each client gets in and sees its own realm, no other.
BOOST_AUTO_TEST_CASE(each_client_gets_in_and_sees_the_realms)
{
    Server server;
    server.start();
    server.account("player");
    server.ok("realm.create", {{"name", "Ashwood"}, {"expansion", "classic"}, {"online", true}, {"port", 8085}});
    server.ok("realm.create", {{"name", "Orchard"}, {"expansion", "tbc"}, {"online", true}, {"port", 8086}});
    server.ok("realm.create", {{"name", "Northgate"}, {"expansion", "wotlk"}, {"online", true}, {"port", 8087}});
    server.ok("realm.create", {{"name", "GM Island"}, {"expansion", "wotlk"}, {"online", true}, {"allowed_security", 2}});
    std::map<std::uint16_t, std::string> const own{{5875, "Ashwood"}, {8606, "Orchard"}, {12340, "Northgate"}};
    for (auto const build : clients)
        BOOST_TEST_CONTEXT("build " << build)
        {
            Wire wire{server.port()};
            TestClient client{build, "player", "player", build};
            BOOST_TEST_REQUIRE(tcp_login(wire, client).in(client));
            for (int again = 0; again < 2; ++again) // the client asks every few seconds
            {
                auto const list = realm_list(wire, client);
                BOOST_REQUIRE(list.has_value());
                BOOST_TEST(list->count == 1U);
                BOOST_TEST(find(*list, "GM Island") == nullptr);
                for (auto const& [other, name] : own)
                    BOOST_TEST((find(*list, name) != nullptr) == (other == build), name);
                BOOST_TEST(online(find(*list, own.at(build))));
                BOOST_TEST(find(*list, own.at(build))->address.starts_with("127.0.0.1:"));
            }
        }
    BOOST_TEST(server.becomes("SELECT count(*) FROM account_logon", 3));
    server.ok("account.set", {{"name", "player"}, {"gm", 2}});
    BOOST_TEST(online(find(realms_of(server, 12340, "player"), "GM Island")));
}

BOOST_AUTO_TEST_CASE(a_wrong_password_and_an_unknown_account_look_the_same)
{
    Server server;
    server.start().account("player");
    for (auto const build : clients)
        BOOST_TEST_CONTEXT("build " << build)
        {
            auto const begin = std::chrono::steady_clock::now();
            auto const wrong = server.login(build, "player", "wrong");
            BOOST_TEST((std::chrono::steady_clock::now() - begin >= 100ms)); // at once, 3.3.5a may miss the answer
            auto const unknown = server.login(build, "nobody", "nothing");
            BOOST_REQUIRE(wrong.proof && unknown.challenge && unknown.proof);
            BOOST_TEST((wrong.proof->result == AuthResult::unknown_account));
            BOOST_TEST((unknown.proof->result == AuthResult::unknown_account));
            BOOST_TEST(unknown.challenge->challenge.has_value());
        }
    BOOST_TEST(server.becomes("SELECT failed_logins FROM account", 3));
    BOOST_TEST(server.gets_in(12340, "PLAYER", "Player")); // case does not matter
    BOOST_TEST(server.becomes("SELECT failed_logins FROM account", 0));
}

// Too many wrong passwords: a ban, in memory at once, then on disk; it survives a restart.
BOOST_AUTO_TEST_CASE(wrong_passwords_end_in_a_ban)
{
    Server server{{{"wrong_pass.max_count", "3"}, {"wrong_pass.ban_type", "account"}, {"wrong_pass.ban_time_s", "3600"}}};
    server.start().account("brute");
    for (int i = 0; i < 3; ++i)
        BOOST_TEST((server.answer("brute", "guess") == AuthResult::unknown_account));
    BOOST_TEST(eventually([&] { return server.answer("brute", "brute") == AuthResult::suspended; }));
    BOOST_TEST(server.becomes("SELECT count(*) FROM account_ban WHERE expires_at IS NOT NULL", 1));
    server.stop();
    server.start();
    BOOST_TEST((server.answer("brute", "brute") == AuthResult::suspended));
}

// With nothing set: ten wrong passwords from one address, on accounts that are there or not, and it is out. The accounts are not:
// their players come from elsewhere.
BOOST_AUTO_TEST_CASE(who_guesses_passwords_is_out_and_not_the_players)
{
    Server server{{{"login.exempt_loopback", "false"}}};
    server.start().account("ann");
    server.account("ben");
    auto const from = [&](std::string const& address, std::string const& name, std::string const& password) {
        return server.login(12340, name, password, {}, address).answer();
    };
    std::array<std::string, 3> const names{"ann", "ben", "nobody"};
    for (std::size_t i = 0; i < 9; ++i)
        BOOST_TEST((from("127.0.0.1", names.at(i % 3), "guess") == AuthResult::unknown_account));
    BOOST_TEST((from("127.0.0.1", "ben", "ben") == AuthResult::success)); // that of the guesser, who hopes it starts again
    for (std::size_t i = 0; i < 4; ++i)
        BOOST_TEST((from("127.0.0.1", names.at((i % 2) * 2), "guess") == AuthResult::unknown_account));
    BOOST_TEST(eventually([&] { return from("127.0.0.1", "ann", "ann") == AuthResult::no_access; }));
    BOOST_TEST(server.becomes("SELECT count(*) FROM ip_ban WHERE ip = '127.0.0.1' AND expires_at IS NOT NULL", 1));
#ifndef __APPLE__ // it has one local address
    for (auto const& name : {"ann", "ben"})
        BOOST_TEST((from("127.0.0.3", name, name) == AuthResult::success));
#endif
    BOOST_TEST(server.value("SELECT count(*) FROM account_ban") == 0);
    BOOST_TEST(server.log().contains("address 127.0.0.1 is banned for 600 s"));
}

// This machine is never closed out, when it skips the other limits: behind a proxy on it, everyone comes from it.
BOOST_AUTO_TEST_CASE(this_machine_is_not_banned)
{
    Server server;
    server.start().account("ann");
    for (int i = 0; i < 12; ++i)
        BOOST_TEST((server.answer("ann", "guess") == AuthResult::unknown_account));
    BOOST_TEST((server.answer("ann", "ann") == AuthResult::success));
}

BOOST_AUTO_TEST_CASE(an_authenticator_is_asked_for)
{
    Server server;
    server.start().account("dora");
    auto const secret = std::string{server.ok("account.totp", {{"name", "dora"}, {"enable", true}}).at("secret").as_string()};
    std::int64_t step = -1; // a code works once: the three that are taken now, in their order
    for (auto const build : clients) // 1.12.1: its grid of digits
        BOOST_TEST_CONTEXT("build " << build)
        {
            BOOST_TEST(server.gets_in(build, "dora", "dora", {.second_factor = code_now(secret, step++)}));
            BOOST_TEST(!server.gets_in(build, "dora", "dora", {.second_factor = code_now(secret, 10)}));
            BOOST_TEST(!server.gets_in(build, "dora", "dora", {.second_factor = {}, .omit_second_factor = true}));
        }
    server.ok("account.totp", {{"name", "dora"}, {"enable", false}});
    BOOST_TEST(server.gets_in(12340, "dora", "dora"));
}

// Who has the password and tries the codes is stopped as who tries the passwords. A client that sends no code tries none.
BOOST_AUTO_TEST_CASE(wrong_codes_end_in_a_ban)
{
    Server server{{{"wrong_pass.max_count", "3"}, {"wrong_pass.ban_type", "account"}, {"wrong_pass.ban_time_s", "3600"}}};
    server.start().account("dora");
    auto const secret = std::string{server.ok("account.totp", {{"name", "dora"}, {"enable", true}}).at("secret").as_string()};
    for (int i = 0; i < 4; ++i)
        BOOST_TEST(!server.gets_in(12340, "dora", "dora", {.second_factor = {}, .omit_second_factor = true}));
    BOOST_TEST(server.gets_in(12340, "dora", "dora", {.second_factor = code_now(secret)}));
    for (int i = 0; i < 3; ++i)
        BOOST_TEST(!server.gets_in(12340, "dora", "dora", {.second_factor = code_now(secret, 10 + i)}));
    BOOST_TEST(server.becomes("SELECT count(*) FROM account_ban WHERE expires_at IS NOT NULL", 1));
    BOOST_TEST(!server.gets_in(12340, "dora", "dora", {.second_factor = code_now(secret)}));
}

BOOST_AUTO_TEST_CASE(a_client_comes_back_with_its_key)
{
    Server server;
    server.start().account("player");
    for (auto const build : clients)
        BOOST_TEST_CONTEXT("build " << build)
        {
            TestClient client{build, "player", "player", build};
            auto const comes_back = [&] {
                Wire wire{server.port()};
                BOOST_REQUIRE(wire.send(client.reconnect_challenge()));
                auto const challenge = wire.read_until([](auto data) { return data.size() >= 34 || (data.size() >= 2 && data[1] != 0); });
                if (challenge.size() < 34)
                    return false;
                auto const proof = client.reconnect_proof(challenge);
                BOOST_REQUIRE(proof.has_value());
                BOOST_REQUIRE(wire.send(*proof));
                auto const size = [&](auto data) { return answer_size(data, build).value_or(0); }; // as the real client counts
                auto const answer = wire.read_until([&](auto data) { return size(data) != 0; });
                if (answer.size() < 2 || answer[1] != 0)
                    return false;
                BOOST_TEST(answer.size() == size(answer)); // a byte too many would be read as the next answer
                BOOST_TEST(realm_list(wire, client).has_value());
                return true;
            };
            {
                Wire wire{server.port()};
                BOOST_TEST_REQUIRE(tcp_login(wire, client).in(client));
            }
            BOOST_TEST(comes_back());
            // A new password: the old key is worth nothing any more.
            server.ok("account.password", {{"name", "player"}, {"password", "player"}});
            BOOST_TEST(!comes_back());
        }
    BOOST_TEST(server.becomes("SELECT count(*) FROM account_logon", 3)); // coming back is not a login
}

BOOST_AUTO_TEST_CASE(many_at_once_and_garbage)
{
    Server server;
    server.start().account("player");
    std::vector<Wire> wires;
    std::vector<TestClient> all;
    std::vector<ServerChallenge> challenges;
    for (std::size_t i = 0; i < 24; ++i)
    {
        wires.emplace_back(server.port());
        all.emplace_back(clients[i % clients.size()], "player", "player", 1000 + i);
        BOOST_REQUIRE(wires.back().send(all.back().logon_challenge()));
    }
    Wire garbage{server.port()};
    std::array<std::uint8_t, 8> const bytes{0x7F, 1, 2, 3, 4, 5, 6, 7};
    BOOST_REQUIRE(garbage.send(bytes));
    BOOST_TEST(garbage.wait_closed(5s));
    for (auto& wire : wires)
    {
        auto const answer = read_answer(wire, [](auto data) { return decode_challenge_answer(data); });
        BOOST_REQUIRE((answer && answer->challenge));
        challenges.push_back(*answer->challenge);
    }
    for (std::size_t i = 0; i < wires.size(); ++i)
        BOOST_REQUIRE(wires[i].send(all[i].logon_proof(challenges[i]).value()));
    for (std::size_t i = 0; i < wires.size(); ++i)
    {
        auto const answer = read_answer(wires[i], [&](auto data) { return decode_proof_answer(data, all[i].build()); });
        BOOST_REQUIRE((answer && answer->server_proof));
        BOOST_TEST(all[i].check_server_proof(*answer->server_proof));
    }
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(administration)

BOOST_AUTO_TEST_CASE(bans_close_the_door_and_lifts_open_it)
{
    Server server;
    server.start().account("bert");
    server.ok("ban.account", {{"name", "bert"}, {"duration", "1h"}, {"reason", "cheating"}});
    BOOST_TEST((server.answer("bert", "bert") == AuthResult::suspended));
    server.ok("ban.lift", {{"kind", "account"}, {"target", "bert"}});
    BOOST_TEST(server.gets_in(12340, "bert", "bert"));
    server.ok("ban.account", {{"name", "bert"}, {"duration", "permanent"}});
    BOOST_TEST((server.answer("bert", "bert") == AuthResult::banned));
    server.ok("ban.lift", {{"kind", "account"}, {"target", "bert"}});

    server.ok("ban.ip", {{"ip", "127.0.0.1"}, {"duration", "10m"}});
    BOOST_TEST((server.answer("bert", "bert") == AuthResult::no_access));
    server.ok("ban.lift", {{"kind", "ip"}, {"target", "127.0.0.1"}});
    BOOST_TEST(server.gets_in(12340, "bert", "bert"));

    server.ok("account.set", {{"name", "bert"}, {"locked", true}, {"locked_ip", "192.0.2.7"}});
    BOOST_TEST((server.answer("bert", "bert") == AuthResult::suspended));
}

BOOST_AUTO_TEST_CASE(an_account_limited_to_some_clients)
{
    Server server;
    server.start().account("fred");
    for (auto const build : clients)
        BOOST_TEST(server.gets_in(build, "fred", "fred"));
    server.ok("account.set", {{"name", "fred"}, {"clients", "classic,wotlk"}});
    BOOST_TEST(server.gets_in(5875, "fred", "fred"));
    BOOST_TEST((server.answer("fred", "fred", 8606) == AuthResult::version_invalid));
    BOOST_TEST(server.gets_in(12340, "fred", "fred"));
    BOOST_TEST(eventually([&] { return server.log().contains("FRED from 127.0.0.1: the account is limited to other clients"); }));
    server.stop(); // kept
    server.start();
    BOOST_TEST((server.answer("fred", "fred", 8606) == AuthResult::version_invalid));
    server.ok("account.set", {{"name", "fred"}, {"clients", "any"}});
    BOOST_TEST(server.gets_in(8606, "fred", "fred"));
}

BOOST_AUTO_TEST_CASE(a_change_is_seen_at_the_next_login)
{
    Server server;
    server.start().account("carl");
    server.ok("account.password", {{"name", "carl"}, {"password", "new-one"}});
    BOOST_TEST(!server.gets_in(12340, "carl", "carl"));
    BOOST_TEST(server.gets_in(12340, "carl", "new-one"));
    BOOST_TEST(server.refused("account.create", {{"name", "CARL"}, {"password", "x"}}).starts_with("conflict"));
    server.ok("account.delete", {{"name", "carl"}});
    BOOST_TEST((server.answer("carl", "new-one") == AuthResult::unknown_account));
    server.ok("account.restore", {{"name", "carl"}});
    BOOST_TEST(server.gets_in(12340, "carl", "new-one"));
    server.ok("account.delete", {{"name", "carl"}});

    server.account("dave");
    server.ok("realm.create", {{"name", "Here"}, {"expansion", "wotlk"}, {"online", true}});
    BOOST_TEST(online(find(realms_of(server, 12340, "dave"), "Here")));
    server.ok("realm.set", {{"realm", "here"}, {"online", false}});
    auto const offline = realms_of(server, 12340, "dave");
    BOOST_REQUIRE(find(offline, "Here") != nullptr);
    BOOST_TEST(!online(find(offline, "Here")));
    server.ok("setting.set", {{"key", "realm_list.hide_offline"}, {"value", "true"}});
    BOOST_TEST(find(realms_of(server, 12340, "dave"), "Here") == nullptr);
    server.ok("setting.reset", {{"key", "realm_list.hide_offline"}});
    server.ok("realm.set", {{"realm", "Here"}, {"online", true}, {"state", "recommended"}, {"max_players", 300}});
    BOOST_TEST((find(realms_of(server, 12340, "dave"), "Here")->flags & realm_flag::recommended) != 0);
    server.ok("realm.set", {{"realm", "Here"}, {"state", "locked"}});
    auto const closed = realms_of(server, 12340, "dave");
    BOOST_TEST(find(closed, "Here")->locked);
    BOOST_TEST(online(find(closed, "Here"))); // seen, not entered
    BOOST_TEST(server.refused("realm.set", {{"realm", "Here"}, {"state", "open"}}).starts_with("invalid_argument"));
    server.ok("realm.delete", {{"realm", "Here"}});
    server.ok("setting.reset", {{"key", "realm_list.hide_offline"}});
    BOOST_TEST(realms_of(server, 12340, "dave").realms.empty());

    server.account("erin");
    server.ok("setting.set", {{"key", "wrong_pass.ban_type"}, {"value", "account"}});
    server.ok("setting.set", {{"key", "wrong_pass.max_count"}, {"value", "2"}});
    BOOST_TEST((server.answer("erin", "one") == AuthResult::unknown_account));
    BOOST_TEST((server.answer("erin", "two") == AuthResult::unknown_account));
    BOOST_TEST((server.answer("erin", "erin") == AuthResult::suspended));

    // All of it was written, not only remembered.
    server.stop();
    server.start();
    BOOST_TEST(server.gets_in(12340, "dave", "dave"));
    BOOST_TEST((server.answer("carl", "new-one") == AuthResult::unknown_account));
}

BOOST_AUTO_TEST_CASE(the_status_and_the_log_say_what_happens_never_a_secret)
{
    Server server;
    server.start().ok("account.create", {{"name", "eve"}, {"password", "hush-hush"}});
    server.ok("realm.create", {{"name", "Orchard"}, {"expansion", "tbc"}});
    BOOST_TEST(server.gets_in(8606, "eve", "hush-hush"));
    BOOST_TEST(!server.gets_in(8606, "eve", "other-one"));
    BOOST_TEST(eventually([&] { return server.log().contains("wrong password for EVE from 127.0.0.1"); }));
    auto const log = server.log();
    BOOST_TEST(log.contains("login EVE from 127.0.0.1 (build 8606"), log);
    BOOST_TEST(log.contains("account.create eve"), log);
    BOOST_TEST(!log.contains("hush-hush"), log);
    BOOST_TEST(!log.contains("other-one"), log);

    auto const status = server.ok("status");
    BOOST_TEST(status.at("clients").at("port").as_int64() == server.port());
    BOOST_TEST(status.at("clients").at("counters").at("logins").as_int64() == 1);
    BOOST_TEST(status.at("clients").at("counters").at("wrong_passwords").as_int64() == 1);
    BOOST_TEST(status.at("memory").at("accounts").as_int64() == 1);
    BOOST_TEST(status.at("writer").at("health").as_string() == "healthy");
    BOOST_TEST(status.at("service").as_string() == "login");
    auto const brief = server.ok("status", {{"brief", true}});
    BOOST_TEST(brief.at("clients").at("counters").at("logins").as_int64() == 1);
    BOOST_TEST(brief.at("database").at("engine").as_string() == "SQLite");
    BOOST_TEST(!brief.at("database").as_object().contains("schema")); // not read
    BOOST_TEST(brief.at("realms").as_array().size() == 1U);
    BOOST_TEST(brief.at("realms").at(0).at("realm").as_int64() == 1);
    BOOST_TEST(brief.at("realms").at(0).at("name").as_string() == "Orchard");
    BOOST_TEST(brief.at("realms").at(0).at("expansion").as_int64() == 1);
    BOOST_TEST(brief.at("realms").at(0).at("open").as_bool());
    BOOST_TEST(brief.at("realms").at(0).at("state").as_string() == "normal");
    auto const all = json::serialize(status) + json::serialize(server.ok("account.show", {{"name", "eve"}}));
    BOOST_TEST(!all.contains("verifier"), all);
}

// The store away: no realm is said to be there, none is made, the players still log in.
BOOST_AUTO_TEST_CASE(without_its_store)
{
    auto const key = cm::link::KeyPair::generate();
    BOOST_REQUIRE(key.has_value());
    auto const nobody = cm::link::test::pick_port();
    Server server{{}, [&](LoginServiceOptions& options) {
                      options.store = StoreLinkOptions{.port = nobody, .key = *key, .centre_key = key->fingerprint()};
                  }};
    {
        auto db = db::open_database(server.place(), "test", 0);
        BOOST_REQUIRE(db->db.exec("INSERT INTO realm (realm_id, name, name_key) VALUES (1, 'Old', 'old')").has_value());
    }
    server.start().account("player");
    auto const seen = realms_of(server, 12340, "player");
    BOOST_REQUIRE(find(seen, "Old") != nullptr);
    BOOST_TEST(!online(find(seen, "Old")));
    BOOST_TEST(server.refused("realm.create", {{"name", "New"}}).contains("does not answer"));
    BOOST_TEST(server.ok("realm.list").at("realms").as_array().size() == 1U);
    BOOST_TEST(server.ok("status").at("store").as_string() == "not connected");
}

// Written by hand in the database: a client shown this one would lose its whole list.
BOOST_AUTO_TEST_CASE(a_realm_no_client_can_read_is_named_and_the_others_shown)
{
    Server server;
    server.start().account("player");
    server.ok("realm.create", {{"name", "Good"}});
    server.ok("realm.create", {{"name", "Bad"}});
    server.stop();
    {
        auto db = cm::store::Database::open(server.place());
        BOOST_REQUIRE(db.has_value());
        BOOST_REQUIRE(db->exec("UPDATE realm SET address = 'a-very-long-name.of-a-host.example.org' WHERE name = 'Bad'").has_value());
    }
    server.start();
    auto const list = realms_of(server, 12340, "player");
    BOOST_TEST(list.realms.size() == 1U);
    BOOST_TEST(find(list, "Good") != nullptr);
    BOOST_TEST(server.log().contains("shown to nobody: its address is too long"), server.log());
}

// The port of the game clients taken by another program: the service lives, says it, and serves once it can.
BOOST_AUTO_TEST_CASE(a_port_already_taken_is_tried_again_or_changed)
{
    Server first;
    first.start().account("player");
    auto const port = first.port();
    std::mutex mutex;
    std::vector<std::string> said;
    auto const says = [&](std::size_t count) {
        return eventually([&] {
            std::lock_guard const lock{mutex};
            return said.size() == count;
        });
    };
    auto const change = [&](LoginServiceOptions& options) {
        options.port_retry = 100ms;
        options.on_listening = [&](std::string const& why_not) {
            std::lock_guard const lock{mutex};
            said.push_back(why_not);
        };
    };
    Server second{{{"login.port", std::to_string(port)}}, change};
    second.start().account("other");
    BOOST_TEST_REQUIRE(says(1));
    std::this_thread::sleep_for(500ms); // tried again and again, said once
    BOOST_TEST(said.size() == 1U);
    BOOST_TEST(said.front().contains(std::to_string(port)), said.front());
    BOOST_TEST(second.ok("status").at("clients").as_object().contains("not_listening"));
    BOOST_TEST(second.log().contains("cm setting set login.port"));

    // The other one leaves: the port is ours.
    first.stop();
    BOOST_TEST_REQUIRE(says(2));
    BOOST_TEST(said.back().empty());
    BOOST_TEST(second.ok("status").at("clients").at("port").as_int64() == port);
    {
        Wire wire{port};
        TestClient client{12340, "other", "other", 1};
        BOOST_TEST(tcp_login(wire, client).in(client));
    }

    // Or a command gives another port: no restart, no wait.
    said.clear();
    Server third{{{"login.port", std::to_string(port)}}, [&](LoginServiceOptions& options) {
                     change(options);
                     options.port_retry = 1h;
                 }};
    third.start().account("third");
    BOOST_TEST_REQUIRE(says(1));
    auto const free = cm::link::test::pick_port();
    third.ok("setting.set", {{"key", "login.port"}, {"value", std::to_string(free)}});
    BOOST_TEST_REQUIRE(says(2));
    Wire wire{free};
    TestClient client{5875, "third", "third", 2};
    BOOST_TEST(tcp_login(wire, client).in(client));
}

BOOST_AUTO_TEST_CASE(what_prevents_a_start_is_named)
{
    Server first;
    first.start();
    Server beside{{}, [&](LoginServiceOptions& options) { options.data_dir = first.dir(); }};
    auto const twice = beside.open();
    BOOST_TEST(!twice.empty()); // the socket of the commands is the other's

    Server wrong;
    {
        auto db = cm::store::Database::open(wrong.place());
        BOOST_REQUIRE(db.has_value());
        BOOST_REQUIRE(db->exec("UPDATE setting SET value = 'loud' WHERE setting_key = 'login.port'").has_value());
    }
    auto const setting = wrong.open();
    BOOST_TEST(setting.contains("login.port"), setting);

    Server newer;
    {
        auto db = cm::store::Database::open(newer.place());
        BOOST_REQUIRE(db.has_value());
        BOOST_REQUIRE(db->exec("UPDATE schema_version SET version = 999").has_value());
    }
    BOOST_TEST(newer.open().contains("the database"));
    BOOST_TEST(newer.value("SELECT version FROM schema_version") == 999); // left as it was
}

BOOST_AUTO_TEST_SUITE_END()

// Its disk slow, failing, or stuck: the players never wait for it.
BOOST_AUTO_TEST_SUITE(disk)

struct Faults // gone with the test, whatever happens
{
    explicit Faults(vfs::Faults const& faults, fs::path const& dir) { vfs::set_faults(faults, dir); }
    ~Faults() { vfs::clear_faults(); }
    Faults(Faults const&) = delete;
    Faults& operator=(Faults const&) = delete;
};

BOOST_AUTO_TEST_CASE(a_slow_disk_slows_no_login)
{
    Server server;
    server.start().account("player");
    constexpr int logins = 12;
    {
        Faults const slow{{.sync_delay = 1500ms}, server.dir()};
        std::thread command{[&] { (void)server.command("account.set", {{"name", "player"}, {"gm", 1}}); }}; // it waits, alone
        std::this_thread::sleep_for(100ms);
        auto const begin = std::chrono::steady_clock::now();
        for (int i = 0; i < logins; ++i)
            BOOST_TEST(server.gets_in(8606, "player", "player"));
        auto const took = std::chrono::steady_clock::now() - begin;
        // And the commands that need no disk are answered meanwhile.
        BOOST_TEST(server.command("status", {}, 1s).has_value());
        command.join();
        BOOST_TEST((took < logins * 500ms));
        BOOST_TEST(eventually([&] { return server.service().disk().stats().sync_ms_max >= 1400; }));
    }
    server.stop(); // everything is written before the end
    BOOST_TEST(server.value("SELECT count(*) FROM account_logon") == logins);
    BOOST_TEST(server.value("SELECT security_level FROM account") == 1);
}

BOOST_AUTO_TEST_CASE(a_failing_disk_keeps_the_logins_and_refuses_the_commands)
{
    Server server{{}, [](LoginServiceOptions& options) { options.disk.writer.retry_interval = 100ms; }};
    server.start().account("player");
    {
        Faults const failing{{.fail_sync = true}, server.dir()};
        BOOST_TEST(server.gets_in(8606, "player", "player"));
        BOOST_TEST_REQUIRE(eventually([&] { return server.service().disk().degraded(); }));
        BOOST_TEST(server.gets_in(8606, "player", "player"));
        BOOST_TEST(server.refused("account.set", {{"name", "player"}, {"gm", 3}}).starts_with("unavailable"));
        BOOST_TEST(server.refused("account.list").starts_with("unavailable"));
        BOOST_TEST(server.ok("status").at("writer").at("health").as_string() == "degraded");
    }
    BOOST_TEST_REQUIRE(eventually([&] { return !server.service().disk().degraded(); }));
    BOOST_TEST(server.becomes("SELECT count(*) FROM account_logon", 2));
    BOOST_TEST(server.value("SELECT security_level FROM account") == 0);
    server.ok("account.set", {{"name", "player"}, {"gm", 3}});
}

BOOST_AUTO_TEST_CASE(a_full_queue_keeps_the_logins)
{
    Server server{{}, [](LoginServiceOptions& options) { options.disk.writer.max_queued_jobs = 4; }};
    server.start().account("player");
    constexpr int logins = 12;
    {
        Faults const slow{{.sync_delay = 2s}, server.dir()};
        for (int i = 0; i < logins; ++i)
            BOOST_TEST(server.gets_in(8606, "player", "player"));
        BOOST_TEST(server.service().disk().stats().refused_jobs > 0U);
        BOOST_TEST(server.service().disk().stats().waiting_jobs <= 4U);
    }
    BOOST_TEST_REQUIRE(eventually([&] { return !server.service().disk().degraded(); }));
    auto const refused = static_cast<std::int64_t>(server.service().disk().stats().refused_jobs);
    server.stop();
    BOOST_TEST(server.value("SELECT count(*) FROM account_logon") == logins - refused);
    BOOST_TEST(server.log().contains("a login was not recorded"));
}

BOOST_AUTO_TEST_CASE(the_watchdog_names_a_stuck_writer)
{
    cm::supervise::Watchdog watchdog;
    Server server{{}, [&](LoginServiceOptions& options) {
                      options.watchdog = &watchdog;
                      options.limits = {.network = 5s, .control = 5s, .writer = 400ms};
                  }};
    server.start();
    BOOST_TEST(watchdog.size() == 3U);
    std::this_thread::sleep_for(1s);
    BOOST_TEST(!watchdog.check().has_value());
    std::atomic<bool> held{true};
    cm::store::Job job;
    job.body = [&held](cm::store::Database&) -> cm::expected<void, cm::store::Error> {
        while (held)
            std::this_thread::sleep_for(10ms);
        return {};
    };
    server.service().disk().post(std::move(job));
    std::optional<cm::supervise::Watchdog::Stuck> stuck;
    BOOST_TEST(eventually([&] { return (stuck = watchdog.check()).has_value(); }));
    auto const status = server.command("status", {}, 5s); // what is asked first when something is stuck
    held = false;
    BOOST_TEST((status && status->at("writer").at("waiting").to_number<int>() > 0 && status->as_object().contains("totals")));
    BOOST_REQUIRE(stuck.has_value());
    BOOST_TEST(stuck->name == "database");
    BOOST_TEST(eventually([&] { return !watchdog.check().has_value(); }));
    server.stop();
    BOOST_TEST(watchdog.size() == 0U);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(memory)

AccountRecord account(std::uint32_t id, std::string name)
{
    AccountRecord out;
    out.id = id;
    out.name = std::move(name);
    return out;
}

BOOST_AUTO_TEST_CASE(memory_follows_the_login_and_durable_writes)
{
    AccountMemory memory;
    memory.load({db::AccountImage{account(1, "ALICE"), 0}, db::AccountImage{account(2, "BOB"), 1}},
        {db::IpBanImage{"10.0.0.1", std::nullopt}, db::IpBanImage{"10.0.0.2", 500}});
    BOOST_TEST(memory.size() == 2U);
    BOOST_TEST(memory.is_ip_banned("10.0.0.1", 1000).value());
    BOOST_TEST(!memory.is_ip_banned("10.0.0.2", 1000).value()); // expired
    BOOST_TEST(memory.failed_logins(2) == 1U);
    BOOST_TEST(memory.ip_bans() == 2U);
    memory.purge(1000);
    BOOST_TEST(memory.ip_bans() == 1U);

    WrongPassPolicy const policy{.max_count = 3, .ban_time = std::chrono::seconds{60}, .target = WrongPassPolicy::Target::ip};
    auto first = memory.wrong_password(2, "10.0.0.9", 1000, policy);
    BOOST_TEST(first.failed_logins == 2U); // one was stored
    BOOST_TEST(first.from_address == 1U);
    BOOST_TEST((first.ban == AppliedEvent::Ban::none));
    BOOST_TEST((memory.wrong_password(2, "10.0.0.9", 1000, policy).ban == AppliedEvent::Ban::none)); // 3 on BOB, 2 from there
    auto banned = memory.wrong_password(2, "10.0.0.9", 1000, policy);
    BOOST_TEST((banned.ban == AppliedEvent::Ban::ip));
    BOOST_TEST(banned.from_address == 3U);
    BOOST_TEST(banned.failed_logins == 4U); // not a ban of the account: it is still not known whether its player came back
    // Pending: in force at once, before its write.
    BOOST_TEST(memory.is_ip_banned("10.0.0.9", 1000).value());
    BOOST_TEST(memory.pending_bans() == 1U);
    // Its write failed: memory = disk, the ban goes.
    memory.ban_written(banned.pending, false);
    BOOST_TEST(!memory.is_ip_banned("10.0.0.9", 1000).value());

    WrongPassPolicy const account_policy{.max_count = 1, .ban_time = std::chrono::seconds{60},
        .target = WrongPassPolicy::Target::account};
    auto const on_account = memory.wrong_password(1, "10.0.0.8", 1000, account_policy);
    BOOST_TEST((on_account.ban == AppliedEvent::Ban::account));
    // A durable write that touched the account (its row read back without the pending ban) keeps the pending ban...
    db::ImageChanges changes;
    auto renamed = account(1, "ALICE");
    renamed.gm_level = 2;
    changes.accounts.emplace_back(1, db::AccountImage{renamed, 0});
    memory.apply(changes);
    auto found = memory.find_account("ALICE", 1000).value();
    BOOST_REQUIRE(found.has_value());
    BOOST_TEST(found->gm_level == 2U);
    BOOST_TEST(found->bans.size() == 1U);
    // ...which, once durable, is an ordinary ban; it expires.
    memory.ban_written(on_account.pending, true);
    BOOST_TEST(memory.pending_bans() == 0U);
    BOOST_TEST(memory.find_account("ALICE", 1000).value()->bans.size() == 1U);
    BOOST_TEST(memory.find_account("ALICE", 1061).value()->bans.empty());

    // Deleted by a durable write: gone, and a later success changes nothing.
    db::ImageChanges deleted;
    deleted.accounts.emplace_back(2, std::nullopt);
    deleted.ip_bans.emplace_back("10.0.0.1", std::nullopt);
    memory.apply(deleted);
    BOOST_TEST(!memory.find_account("BOB", 1000).value().has_value());
    BOOST_TEST(!memory.is_ip_banned("10.0.0.1", 1000).value());
    memory.login_succeeded(2, "10.0.0.8");
    BOOST_TEST(memory.size() == 1U);
    (void)memory.wrong_password(1, "10.0.0.8", 1000, policy);
    BOOST_TEST(memory.failed_logins(1) == 1U);
    memory.login_succeeded(1, "10.0.0.8");
    BOOST_TEST(memory.failed_logins(1) == 0U);
    BOOST_TEST(memory.bytes() > 0U);
}

// What is tried from an address counts together, whatever the accounts; what others do elsewhere does not.
BOOST_AUTO_TEST_CASE(wrong_passwords_are_counted_by_address)
{
    AccountMemory memory;
    memory.load({db::AccountImage{account(1, "ALICE"), 0}, db::AccountImage{account(2, "BOB"), 0}}, {});
    WrongPassPolicy const policy{.max_count = 3, .ban_time = std::chrono::seconds{900}, .target = WrongPassPolicy::Target::ip};
    auto const bans = [&](std::uint32_t id, std::string const& ip, std::int64_t now) {
        return memory.wrong_password(id, ip, now, policy).ban != AppliedEvent::Ban::none;
    };
    // Two passwords on an account from anywhere else change nothing for its player.
    BOOST_TEST(!bans(1, "10.0.0.1", 1000));
    BOOST_TEST(!bans(1, "10.0.0.2", 1000));
    BOOST_TEST(!bans(1, "10.0.0.3", 1000));
    BOOST_TEST(!memory.is_ip_banned("10.0.0.3", 1000).value());
    BOOST_TEST(memory.find_account("ALICE", 1000).value()->bans.empty());
    // One on each account, one on a name nobody has.
    BOOST_TEST(!bans(1, "10.0.0.4", 1000));
    BOOST_TEST(!bans(2, "10.0.0.4", 1000));
    BOOST_TEST(bans(0, "10.0.0.4", 1000));
    BOOST_TEST(memory.is_ip_banned("10.0.0.4", 1899).value());
    BOOST_TEST(!memory.is_ip_banned("10.0.0.4", 1900).value());
    // A login forgets those of its account only: an account of one's own does not wipe out the others.
    BOOST_TEST(!bans(1, "10.0.0.5", 1000));
    BOOST_TEST(!bans(2, "10.0.0.5", 1000));
    memory.login_succeeded(2, "10.0.0.5");
    BOOST_TEST(!bans(2, "10.0.0.5", 1000));
    memory.login_succeeded(2, "10.0.0.5");
    BOOST_TEST(!bans(1, "10.0.0.5", 1000));
    BOOST_TEST(bans(1, "10.0.0.5", 1000));
    // A player who mistypes now and then is never banned; one address of a /64 counts for all.
    BOOST_TEST(!bans(1, "10.0.0.6", 1000));
    BOOST_TEST(!bans(1, "10.0.0.6", 1500));
    BOOST_TEST(!bans(1, "10.0.0.6", 1900)); // the first is forgotten
    BOOST_TEST(bans(1, "10.0.0.6", 2399));
    BOOST_TEST(!bans(1, "2001:db8:7:7::1", 1000));
    BOOST_TEST(!bans(1, "2001:db8:7:7::2", 1000));
    BOOST_TEST(bans(1, "2001:db8:7:7::3", 1000));
    // This machine, when it is exempt.
    auto exempt = policy;
    exempt.exempt_loopback = true;
    for (int i = 0; i < 9; ++i)
        BOOST_TEST((memory.wrong_password(1, "127.0.0.1", 1000, exempt).ban == AppliedEvent::Ban::none));
    BOOST_TEST((memory.wrong_password(1, "10.0.0.7", 1000, exempt).from_address == 1U));
}

BOOST_AUTO_TEST_CASE(a_code_is_used_once_until_the_authenticator_changes)
{
    AccountMemory memory;
    auto one = account(1, "ALICE");
    one.totp_secret = "JBSWY3DPEHPK3PXP";
    memory.load({db::AccountImage{one, 0}}, {});
    BOOST_TEST(memory.use_code(1, 100));
    BOOST_TEST(!memory.use_code(1, 100));
    BOOST_TEST(!memory.use_code(1, 99));
    auto const written = [&] {
        db::ImageChanges changes;
        changes.accounts.emplace_back(1, db::AccountImage{one, 0});
        memory.apply(changes);
    };
    one.gm_level = 1;
    written(); // something else of the account
    BOOST_TEST(!memory.use_code(1, 100));
    one.totp_secret = "GEZDGNBVGY3TQOJQ";
    written();
    BOOST_TEST(memory.use_code(1, 100));
}

BOOST_AUTO_TEST_CASE(an_ipv6_ban_closes_a_whole_range)
{
    AccountMemory memory;
    memory.load({db::AccountImage{account(1, "ALICE"), 0}},
        {db::IpBanImage{"2001:db8:1:2::/64", std::nullopt}, db::IpBanImage{"2001:db8:9::1", std::nullopt}});
    auto const banned = [&](std::string_view ip) { return memory.is_ip_banned(ip, 1000).value(); };
    BOOST_TEST(banned("2001:db8:1:2::1"));
    BOOST_TEST(banned("2001:db8:1:2:aaaa::9"));
    BOOST_TEST(!banned("2001:db8:1:3::1"));
    BOOST_TEST(banned("2001:db8:9::1")); // alone, by an older version
    BOOST_TEST(!banned("2001:db8:9::2"));
    // The one a login makes: at once, then once it is written.
    WrongPassPolicy const policy{.max_count = 1, .ban_time = std::chrono::seconds{60}, .target = WrongPassPolicy::Target::ip};
    auto const made = memory.wrong_password(1, "2001:db8:5:6::7", 1000, policy);
    BOOST_TEST(banned("2001:db8:5:6::8"));
    memory.ban_written(made.pending, true);
    BOOST_TEST(banned("2001:db8:5:6::8"));
    BOOST_TEST(!memory.is_ip_banned("2001:db8:5:6::8", 1061).value());
}

BOOST_AUTO_TEST_CASE(a_realm_fills)
{
    RealmMemory memory;
    std::vector<RealmEntry> one(1);
    one[0].id = 3;
    one[0].max_players = 10;
    memory.set(one);
    BOOST_TEST(memory.realms()[0].population == 0.0f);
    memory.set_players(3, 5);
    memory.set_players(4, 99);
    BOOST_TEST(memory.realms()[0].population == 1.0f);
    memory.set_players(3, 10);
    BOOST_TEST((memory.realms()[0].flags & realm_flag::full) != 0);
    memory.set(one); // written again: those who play still do
    BOOST_TEST((memory.realms()[0].flags & realm_flag::full) != 0);
    memory.set_players(3, 9);
    BOOST_TEST((memory.realms()[0].flags & realm_flag::full) == 0);
}

BOOST_AUTO_TEST_CASE(realms_as_the_store_says)
{
    RealmMemory memory;
    std::vector<RealmEntry> two(2);
    two[0].id = 1;
    two[0].online = true;
    two[1].id = 2;
    memory.set(two);
    BOOST_TEST(memory.realms().front().online); // no store to ask
    memory.set_ready({});
    BOOST_TEST(!memory.realms().front().online);
    memory.set_ready({1, 2});
    BOOST_TEST(memory.realms().front().online);
    BOOST_TEST(!memory.realms().back().online); // put offline by hand: it stays so

    std::vector<RealmMemory::Count> const told{{7, 1, 3}, {7, 2, 1}, {4000000000, 1, 10}};
    memory.set_counts(told, true);
    BOOST_TEST(memory.character_count(7, 1) == 3);
    BOOST_TEST(memory.character_count(7, 2) == 1);
    BOOST_TEST(memory.character_count(4000000000, 1) == 10);
    BOOST_TEST(memory.character_count(8, 1) == 0);
    memory.set_counts(std::vector<RealmMemory::Count>{{7, 1, 0}}, false);
    BOOST_TEST(memory.character_count(7, 1) == 0);
    BOOST_TEST(memory.character_count(7, 2) == 1);
    memory.set_counts({}, true);
    BOOST_TEST(memory.character_count(7, 2) == 0);
}

BOOST_AUTO_TEST_SUITE_END()

// --- The relay ---

namespace
{

namespace msg = cm::link::msg;

// Its link to the login service, and what it is told of the accounts. It can fall, with its players or without.
class RelaySide
{
public:
    RelaySide(std::uint16_t port, cm::link::KeyPair key, cm::link::Fingerprint const& centre) : m_port(port), m_key(std::move(key)), m_centre(centre) { start(); }
    ~RelaySide()
    {
        stop();
        m_work.reset();
        m_thread.join();
    }
    RelaySide(RelaySide const&) = delete;
    RelaySide& operator=(RelaySide const&) = delete;

    void start()
    {
        cm::link::Reconnector::Options options;
        options.client.host = "127.0.0.1";
        options.client.port = m_port;
        options.client.server_key = m_centre;
        options.client.name = "relay";
        options.client.software = "test";
        options.client.server_role = cm::link::PeerRole::login;
        options.client.role = cm::link::PeerRole::relay;
        options.client.transport = cm::link::Transport::network;
        options.first_delay = 10ms;
        options.max_delay = 100ms;
        call([&] {
            m_link = cm::link::Reconnector::create(m_io.get_executor(), cm::link::make_tls_context(m_key).value(), std::move(options));
            m_link->on_connected([this](std::shared_ptr<cm::link::Connection> const& connection) { came(connection); });
            m_link->start();
        });
    }
    void stop()
    {
        call([&] {
            m_welcomed = false;
            if (!m_link)
                return;
            auto const connection = m_link->connection();
            m_link->stop();
            if (connection)
                connection->abort();
            m_link.reset();
        });
    }
    bool welcomed()
    {
        return eventually([this] { return call([this] { return m_welcomed; }); });
    }

    msg::SessionOpened open(std::uint64_t session, std::uint8_t realm, TestClient const& client, std::uint32_t seed)
    {
        auto const proof = make_session_proof(client.account(), client.session_key(), seed, 1);
        auto const answer = ask(msg::SessionOpen{.session = session, .realm = realm, .client_family = std::string{*client_family_of(client.build())}, .build = client.build(),
            .account = client.account(), .address = "192.0.2.1", .locale = "enUS", .proof = {proof.begin(), proof.end()}});
        if (answer.verdict == msg::SessionVerdict::ok)
            call([&] { m_sessions.push_back({session, realm, answer.account, 0}); });
        return answer;
    }
    void close(std::uint64_t session)
    {
        call([&] { std::erase_if(m_sessions, [session](msg::RelaySession const& one) { return one.session == session; }); });
        BOOST_TEST(ask(msg::SessionClose{.session = session}).freed);
    }
    // Who was sent away, and it is done.
    void hold_on(bool to_him)
    {
        call([&] {
            m_holds_on = to_him;
            if (to_him || !m_link || !m_link->connection())
                return;
            for (auto const command : std::exchange(m_not_done, {}))
                (void)m_link->connection()->notify(msg::CommandAck{.command_id = command, .result = cm::link::CommandResult::done, .code = 0, .value = 0, .detail = {}});
        });
    }
    std::vector<std::uint64_t> kicked()
    {
        return call([&] { return m_kicked; });
    }
    // How long an account is silenced for, as it was told last; and how many times it was told.
    std::pair<std::uint32_t, std::size_t> mute_of(std::uint32_t account)
    {
        return call([&] {
            std::pair<std::uint32_t, std::size_t> out;
            for (auto const& one : m_facts)
                if (one.account == account)
                    out = {one.mute_remaining_s, out.second + 1};
            return out;
        });
    }

private:
    void came(std::shared_ptr<cm::link::Connection> const& connection)
    {
        connection->on<msg::AccountFacts>([this](msg::AccountFacts const& facts) { m_facts.insert(m_facts.end(), facts.accounts.begin(), facts.accounts.end()); });
        connection->on<msg::Kick>([this, weak = std::weak_ptr{connection}](msg::Kick const& kick) {
            m_kicked.push_back(kick.session);
            std::erase_if(m_sessions, [&](msg::RelaySession const& one) { return one.session == kick.session; });
            if (m_holds_on)
                return m_not_done.push_back(kick.command_id);
            if (auto const to = weak.lock())
                (void)to->notify(msg::CommandAck{.command_id = kick.command_id, .result = cm::link::CommandResult::done, .code = 0, .value = 0, .detail = {}});
        });
        connection->on<msg::RelayRealms>([weak = std::weak_ptr{connection}](msg::RelayRealms const& realms) {
            msg::RelayServes serves;
            for (auto const& one : realms.realms)
                serves.realms.push_back({one.realm, {}});
            if (auto const to = weak.lock())
                (void)to->notify(serves);
        });
        connection->request(msg::RelayHello{.capacity = 100, .sessions = m_sessions}, [this](cm::expected<msg::RelayWelcome, cm::link::Error> const& welcome) {
            if (!welcome)
                return;
            m_facts.insert(m_facts.end(), welcome->facts.begin(), welcome->facts.end());
            m_welcomed = true;
        });
    }
    template <class F>
    auto call(F f) -> std::invoke_result_t<F&>
    {
        std::packaged_task<std::invoke_result_t<F&>()> task{std::move(f)};
        auto result = task.get_future();
        boost::asio::post(m_io, [&task] { task(); });
        return result.get();
    }
    template <class T>
    typename T::Reply ask(T const& wanted)
    {
        auto const promise = std::make_shared<std::promise<cm::expected<typename T::Reply, cm::link::Error>>>();
        auto answer = promise->get_future();
        call([&] {
            auto const connection = m_link->connection();
            BOOST_REQUIRE(connection != nullptr);
            connection->request(wanted, [promise](auto reply) { promise->set_value(std::move(reply)); }, 10s);
        });
        auto got = answer.get();
        BOOST_REQUIRE_MESSAGE(got, (got ? std::string{} : got.error().message));
        return *got;
    }

    std::uint16_t m_port;
    cm::link::KeyPair m_key;
    cm::link::Fingerprint m_centre;
    boost::asio::io_context m_io{1};
    std::optional<boost::asio::executor_work_guard<boost::asio::io_context::executor_type>> m_work{m_io.get_executor()};
    // On its thread.
    std::shared_ptr<cm::link::Reconnector> m_link;
    std::vector<msg::RelaySession> m_sessions;
    std::vector<msg::AccountFact> m_facts;
    std::vector<std::uint64_t> m_kicked;
    std::vector<std::uint64_t> m_not_done; // the orders
    bool m_holds_on = false;
    bool m_welcomed = false;
    std::thread m_thread{[this] { m_io.run(); }};
};

struct WithRelay
{
    cm::link::KeyPair centre = cm::link::KeyPair::generate().value();
    cm::link::KeyPair relay_key = cm::link::KeyPair::generate().value();
    std::uint16_t door = cm::link::test::pick_port();
    Server server{{}, [this](LoginServiceOptions& options) {
                      options.relay = RelayDoorOptions{.listen = {boost::asio::ip::address_v4::loopback(), door}, .key = centre, .relay = relay_key.fingerprint(), .map = {},
                          .software = "test", .transport = cm::link::Transport::network};
                      options.trash = {.look = 100ms, .again = 50ms};
                  }};
    std::optional<RelaySide> relay;

    WithRelay()
    {
        server.start();
        relay.emplace(door, relay_key, centre.fingerprint());
        BOOST_REQUIRE(relay->welcomed());
    }
    // Logged in, with the key it proves itself with to the relay.
    TestClient logged_in(std::uint16_t build, std::string const& name) const
    {
        Wire wire{server.port()};
        TestClient client{build, name, name, 77};
        BOOST_REQUIRE(tcp_login(wire, client).in(client));
        return client;
    }
    json::object shown(std::int64_t realm) const
    {
        auto const all = server.ok("realm.list");
        for (auto const& one : all.at("realms").as_array())
            if (one.at("id").as_int64() == realm)
                return one.as_object();
        return {};
    }
};

} // namespace

BOOST_FIXTURE_TEST_SUITE(the_relay, WithRelay)

BOOST_AUTO_TEST_CASE(a_player_is_silenced_while_he_plays)
{
    server.ok("realm.create", {{"name", "One"}, {"expansion", "wotlk"}});
    server.account("bob");
    server.account("eve");
    auto const bob = relay->open(1, 1, logged_in(12340, "bob"), 5);
    auto const eve = relay->open(2, 1, logged_in(12340, "eve"), 5);
    BOOST_REQUIRE((bob.verdict == msg::SessionVerdict::ok));
    BOOST_TEST(bob.facts.mute_remaining_s == 0U);
    auto const hears = [&](std::uint32_t least, std::uint32_t most) {
        return eventually([&] {
            auto const [left, times] = relay->mute_of(bob.account);
            return times > 0 && left >= least && left <= most;
        });
    };
    server.ok("account.set", {{"name", "bob"}, {"mute", "2h"}});
    BOOST_TEST(hears(7100, 7200));
    server.ok("account.set", {{"name", "bob"}, {"mute", "off"}});
    BOOST_TEST(hears(0, 0));
    BOOST_TEST(relay->mute_of(eve.account).second == 0U); // nothing changed of her
    // While its link is down, then while the login service is: it knows as soon as it is back.
    relay->stop();
    server.ok("account.set", {{"name", "bob"}, {"mute", "1h"}});
    relay->start();
    BOOST_REQUIRE(relay->welcomed());
    BOOST_TEST(hears(3500, 3600));
    server.ok("account.set", {{"name", "bob"}, {"mute", "off"}});
    BOOST_TEST(hears(0, 0));
    server.ok("account.set", {{"name", "bob"}, {"mute", "3h"}});
    BOOST_TEST(hears(10700, 10800));
    relay->stop();
    server.stop();
    server.start();
    relay->start();
    BOOST_REQUIRE(relay->welcomed());
    server.ok("account.set", {{"name", "bob"}, {"mute", "off"}});
    BOOST_TEST(hears(0, 0));
}

// Each version of the game on its realm, with room for two.
BOOST_AUTO_TEST_CASE(a_realm_fills_and_says_so)
{
    for (auto const* const name : {"ann", "bob", "cid", "dan"})
        server.account(name);
    server.ok("account.set", {{"name", "dan"}, {"gm", 1}});
    std::int64_t realm = 0;
    std::uint64_t session = 0;
    for (auto const& [build, expansion] : {std::pair{std::uint16_t{5875}, "classic"}, {std::uint16_t{8606}, "tbc"}, {std::uint16_t{12340}, "wotlk"}})
        BOOST_TEST_CONTEXT(expansion)
        {
            ++realm;
            auto const here = static_cast<std::uint8_t>(realm);
            server.ok("realm.create", {{"name", expansion}, {"expansion", expansion}, {"port", 9000 + realm}, {"max_players", 2}});
            auto const players = [&](std::int64_t wanted) { return eventually([&] { return shown(realm).at("players").as_int64() == wanted; }); };
            auto const seen = [&] { return realms_of(server, build, "cid").realms.at(0); };
            BOOST_TEST(eventually([&] { return (seen().flags & realm_flag::offline) == 0; }));
            BOOST_TEST(seen().population == 0.0F);
            auto const come = [&](std::string const& name) {
                ++session;
                return relay->open(session, here, logged_in(build, name), static_cast<std::uint32_t>(session)).verdict;
            };
            BOOST_TEST((come("ann") == msg::SessionVerdict::ok));
            BOOST_TEST(players(1));
            BOOST_TEST(seen().population == 1.0F);
            BOOST_TEST((seen().flags & realm_flag::full) == 0);
            BOOST_TEST((come("bob") == msg::SessionVerdict::ok));
            auto const his = session;
            BOOST_TEST(players(2));
            BOOST_TEST((seen().flags & realm_flag::full) != 0);
            BOOST_TEST((come("cid") == msg::SessionVerdict::realm_closed));
            BOOST_TEST(server.log().contains(std::format("does not enter realm {}: it is full", realm)));
            BOOST_TEST((come("dan") == msg::SessionVerdict::ok));
            auto const masters = session;
            BOOST_TEST(players(3));
            // His connection fell, his place is taken by nobody else, and he is back.
            relay->close(his);
            BOOST_TEST(players(2));
            BOOST_TEST((come("cid") == msg::SessionVerdict::realm_closed));
            BOOST_TEST((come("bob") == msg::SessionVerdict::ok));
            BOOST_TEST(players(3));
            auto const all = server.ok("status");
            for (auto const& one : all.at("realms").as_array())
                BOOST_TEST(one.at("players").as_int64() == (one.at("realm").as_int64() == realm ? 3 : 0));
            // No limit: never full.
            server.ok("realm.set", {{"realm", std::to_string(realm)}, {"max_players", 0}});
            BOOST_TEST((seen().flags & realm_flag::full) == 0);
            BOOST_TEST((come("cid") == msg::SessionVerdict::ok));
            // The link falls: nobody can tell any more; it is back, with all of them.
            BOOST_TEST(players(4));
            relay->stop();
            BOOST_TEST(players(0));
            relay->start();
            BOOST_REQUIRE(relay->welcomed());
            BOOST_TEST(players(4));
            for (auto one = session; one != 0; --one)
                if (one == session || one == session - 1 || one == masters || one == his - 1)
                    relay->close(one);
            BOOST_TEST(players(0));
        }
}

BOOST_AUTO_TEST_SUITE_END()

// --- The trash ---

namespace
{

// The store service, for what the trash asks of it. It can be away, or say no.
class StoreSide
{
public:
    StoreSide(std::uint16_t port, cm::link::KeyPair key, cm::link::Fingerprint login) : m_port(port), m_key(std::move(key)), m_login(login) { start(); }
    ~StoreSide()
    {
        stop();
        m_work.reset();
        m_thread.join();
    }
    StoreSide(StoreSide const&) = delete;
    StoreSide& operator=(StoreSide const&) = delete;

    void start()
    {
        std::string why;
        // The port of the one before may take a moment to be free.
        BOOST_REQUIRE_MESSAGE(eventually([&] { return (why = listen()).empty(); }), why);
    }
    // Why not.
    std::string listen()
    {
        return call([&]() -> std::string {
            auto authority = std::make_shared<cm::link::PeerAuthority>();
            authority->pin_centre(m_login, cm::link::PeerRole::login, 1, "login");
            cm::link::ServerOptions options;
            options.name = "store";
            options.role = cm::link::PeerRole::store;
            options.software = "test";
            options.transport = cm::link::Transport::network;
            auto listening = cm::link::Listener::listen(m_io.get_executor(), cm::link::make_tls_context(m_key).value(), {boost::asio::ip::address_v4::loopback(), m_port},
                std::move(authority), std::move(options), [this](std::shared_ptr<cm::link::Connection> connection) { came(std::move(connection)); });
            if (!listening)
                return listening.error().message;
            m_listener = std::move(*listening);
            return {};
        });
    }
    void stop()
    {
        call([&] {
            if (m_listener)
                m_listener->stop();
            m_listener.reset();
            if (m_connection)
                m_connection->abort();
            m_connection.reset();
        });
    }
    // Why it erases nothing; empty: it does.
    void say_no(std::string why)
    {
        call([&] { m_why = std::move(why); });
    }
    std::vector<std::uint32_t> asked()
    {
        return call([&] { return m_asked; });
    }

private:
    void came(std::shared_ptr<cm::link::Connection> connection)
    {
        m_connection = std::move(connection);
        m_connection->on<msg::RealmPlace>([](msg::RealmPlace const&, cm::link::Responder<msg::RealmPlace> const& answer) { (void)answer.reply({.done = true, .why_not = {}}); });
        m_connection->on<msg::SessionTable>(
            [](msg::SessionTable const& table, cm::link::Responder<msg::SessionTable> const& answer) { (void)answer.reply({.version = table.version}); });
        m_connection->on<msg::AccountErase>([this](msg::AccountErase const& wanted, cm::link::Responder<msg::AccountErase> const& answer) {
            m_asked.push_back(wanted.account);
            (void)answer.reply({.done = m_why.empty(), .characters = 2, .why_not = m_why});
        });
        (void)m_connection->notify(msg::RealmsReady{});
        (void)m_connection->notify(msg::CharacterCounts{.full = true, .counts = {{.account = 1, .realm = 1, .count = 3}, {.account = 1, .realm = 9, .count = 1}}});
    }
    template <class F>
    auto call(F f) -> std::invoke_result_t<F&>
    {
        std::packaged_task<std::invoke_result_t<F&>()> task{std::move(f)};
        auto result = task.get_future();
        boost::asio::post(m_io, [&task] { task(); });
        return result.get();
    }

    std::uint16_t m_port;
    cm::link::KeyPair m_key;
    cm::link::Fingerprint m_login;
    boost::asio::io_context m_io{1};
    std::optional<boost::asio::executor_work_guard<boost::asio::io_context::executor_type>> m_work{m_io.get_executor()};
    // On its thread.
    std::shared_ptr<cm::link::Listener> m_listener;
    std::shared_ptr<cm::link::Connection> m_connection;
    std::vector<std::uint32_t> m_asked;
    std::string m_why;
    std::thread m_thread{[this] { m_io.run(); }};
};

struct WithStore
{
    cm::link::KeyPair centre = cm::link::KeyPair::generate().value();
    cm::link::KeyPair login_key = cm::link::KeyPair::generate().value();
    std::uint16_t port = cm::link::test::pick_port();
    Server server{{}, [this](LoginServiceOptions& options) {
                      options.store = StoreLinkOptions{.host = "127.0.0.1", .port = port, .key = login_key, .centre_key = centre.fingerprint(), .software = "test",
                          .transport = cm::link::Transport::network};
                      options.trash = {.look = 100ms, .again = 50ms};
                  }};
    std::optional<StoreSide> store;

    void open_store() { store.emplace(port, centre, login_key.fingerprint()); }
    [[nodiscard]] std::int64_t accounts() const { return server.value("SELECT count(*) FROM account"); }
    [[nodiscard]] std::string still_there(std::string const& name) const
    {
        auto const shown = server.ok("account.show", {{"name", name}});
        auto const* why = shown.as_object().if_contains("still_there");
        return why != nullptr ? std::string{why->as_string()} : std::string{};
    }
};

} // namespace

BOOST_FIXTURE_TEST_SUITE(the_trash, WithStore)

BOOST_AUTO_TEST_CASE(a_deleted_account_looks_as_if_it_never_was)
{
    open_store();
    server.start().account("ann");
    for (auto const build : clients)
        BOOST_TEST(server.gets_in(build, "ann", "ann"));
    server.ok("account.delete", {{"name", "ann"}});
    for (auto const build : clients)
        BOOST_TEST_CONTEXT("build " << build)
        {
            auto const deleted = server.login(build, "ann", "ann");
            auto const unknown = server.login(build, "nobody", "nobody");
            BOOST_REQUIRE(deleted.challenge && deleted.proof && unknown.proof);
            BOOST_TEST(deleted.challenge->challenge.has_value());
            BOOST_TEST((deleted.proof->result == AuthResult::unknown_account));
            BOOST_TEST((unknown.proof->result == AuthResult::unknown_account));
        }
    server.stop(); // kept
    server.start();
    BOOST_TEST((server.answer("ann", "ann") == AuthResult::unknown_account));
    BOOST_TEST(store->asked().empty()); // its day has not come
    BOOST_TEST(server.refused("account.create", {{"name", "ann"}, {"password", "x"}}).contains("cm account restore ANN"));
    BOOST_TEST(eventually([&] { return server.ok("account.show", {{"name", "ann"}}).at("characters") == json::value(4); }));
    server.ok("account.restore", {{"name", "ann"}});
    BOOST_TEST(server.gets_in(12340, "ann", "ann"));
}

// The row goes last, and only once the store said so. What stands in the way is said, and tried again.
BOOST_AUTO_TEST_CASE(an_account_is_erased_once_its_characters_are)
{
    server.start().account("ann");
    server.account("ben");
    server.account("cid");
    BOOST_TEST(server.refused("account.erase", {{"name", "ann"}}).starts_with("invalid_argument"));
    server.ok("account.erase", {{"name", "ann"}, {"yes", true}});
    BOOST_TEST(eventually([&] { return still_there("ann").contains("does not answer"); }));
    BOOST_TEST(server.refused("account.restore", {{"name", "ann"}}).contains("being erased"));
    BOOST_TEST(accounts() == 3);

    open_store();
    store->say_no("realm 2: its database is on fire");
    BOOST_TEST(eventually([&] { return still_there("ann") == "realm 2: its database is on fire"; }));
    BOOST_TEST(accounts() == 3);
    server.stop(); // it falls, and the store after it: nothing is forgotten
    store->stop();
    store->start();
    server.start();
    auto const before = store->asked().size();
    BOOST_TEST(eventually([&] { return store->asked().size() > before + 1; }));
    BOOST_TEST(accounts() == 3);
    store->say_no({});
    BOOST_TEST(eventually([&] { return accounts() == 2; }));
    BOOST_TEST(eventually([&] { return server.log().contains("account ANN is erased for good"); })); // said once it is on the disk
    BOOST_TEST(server.refused("account.show", {{"name", "ann"}}).starts_with("not_found"));

    // Its name is free, its number is not.
    server.account("ann");
    BOOST_TEST(server.value("SELECT account_id FROM account WHERE username = 'ANN'") == 4);
    server.ok("account.erase", {{"name", "ann"}, {"yes", true}});
    BOOST_TEST(eventually([&] { return accounts() == 2; }));
    server.stop();
    server.start().account("ann");
    BOOST_TEST(server.value("SELECT account_id FROM account WHERE username = 'ANN'") == 5);

    for (auto const* name : {"ben", "cid"})
        server.ok("account.delete", {{"name", name}});
    BOOST_TEST(server.refused("account.empty_trash", {{"yes", true}, {"count", 1}}).contains("2 accounts now"));
    server.ok("account.empty_trash", {{"yes", true}, {"count", 2}});
    BOOST_TEST(eventually([&] { return accounts() == 1; }));
}

BOOST_AUTO_TEST_CASE(what_stayed_long_enough_goes_by_itself)
{
    open_store();
    server.start();
    for (auto const* name : {"old", "young", "alive"})
        server.account(name);
    server.ok("account.delete", {{"name", "old"}});
    server.ok("account.delete", {{"name", "young"}});
    server.stop();
    {
        auto db = cm::store::Database::open(server.place(), {.create = false});
        BOOST_REQUIRE(db.has_value());
        constexpr std::int64_t days = 86'400;
        BOOST_REQUIRE(db->exec("UPDATE account SET deleted_at = deleted_at - ? WHERE username = 'OLD'", 30 * days + 5).has_value());
        BOOST_REQUIRE(db->exec("UPDATE account SET deleted_at = deleted_at - ? WHERE username = 'YOUNG'", 29 * days).has_value());
    }
    server.start();
    BOOST_TEST(eventually([&] { return accounts() == 2; }));
    BOOST_TEST(eventually([&] { return server.log().contains("1 accounts were in the trash for 30 days"); }));
    std::this_thread::sleep_for(400ms);
    BOOST_TEST(accounts() == 2);
    BOOST_TEST(store->asked().size() == 1U);
    server.ok("setting.set", {{"key", "account.trash_days"}, {"value", "28"}});
    BOOST_TEST(eventually([&] { return accounts() == 1; }));
}

BOOST_AUTO_TEST_SUITE_END()

// Who plays is sent away first; only then are his characters erased.
BOOST_AUTO_TEST_CASE(a_player_is_sent_away_before_his_account_is_erased)
{
    WithRelay with;
    with.server.account("ann");
    with.server.ok("realm.create", {{"name", "Here"}, {"expansion", "wotlk"}});
    BOOST_REQUIRE((with.relay->open(7, 1, with.logged_in(12340, "ann"), 5).verdict == msg::SessionVerdict::ok));
    with.relay->hold_on(true); // it has not let him go yet
    with.server.ok("account.erase", {{"name", "ann"}, {"yes", true}});
    BOOST_TEST(eventually([&] { return with.relay->kicked() == std::vector<std::uint64_t>{7}; }));
    std::this_thread::sleep_for(300ms);
    BOOST_TEST(with.server.value("SELECT count(*) FROM account") == 1);
    BOOST_TEST(std::string{with.server.ok("account.show", {{"name", "ann"}}).at("still_there").as_string()} == "its player is still connected");
    with.relay->hold_on(false);
    BOOST_TEST(with.server.becomes("SELECT count(*) FROM account", 0));
    BOOST_TEST(eventually([&] { return with.server.ok("status").at("memory").at("accounts").as_int64() == 0; })); // nor in memory
}
