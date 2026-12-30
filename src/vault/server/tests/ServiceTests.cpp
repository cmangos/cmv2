// SPDX-License-Identifier: MIT
// The store service as it runs, in this process: an administrator on its socket, its databases on real files.
#define BOOST_TEST_MODULE cm_vault_service
#include <boost/test/included/unit_test.hpp>

#include "vault/db/Database.h"
#include "vault/server/VaultService.h"

#include <cm/admin/Client.h>
#include <cm/link/Idempotent.h>
#include <cm/link/Reconnector.h>
#include <cm/link/Tls.h>
#include <cm/link/msg/SocialContacts.h>
#include <cm/link/msg/SocialGroup.h>
#include <cm/link/msg/StoreCentre.h>
#include <cm/link/msg/StoreClient.h>
#include <cm/link/msg/StoreScreen.h>
#include <cm/link/msg/StoreTicket.h>
#include <cm/link/test/Ports.h>
#include <cm/log/Log.h>
#include <cm/store/Vfs.h>
#include <cm/test/Lazy.h>
#include <cm/test/TempDir.h>

#include <boost/asio/io_context.hpp>
#include <boost/json/serialize.hpp>

#include <atomic>
#include <chrono>
#include <format>
#include <fstream>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

using namespace cm;
using namespace cm::vault;
using namespace std::chrono_literals;
using link::Expansion;
namespace fs = std::filesystem;
namespace json = boost::json;

namespace
{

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
    explicit Server(std::function<void(VaultServiceOptions&)> given = {}) : change(std::move(given))
    {
        log.add_function({.level = log::Level::debug, .call = [this](log::Level, std::string_view line) {
                              std::lock_guard const lock{mutex};
                              lines += line;
                          }});
    }
    ~Server() { stop(); }
    Server(Server const&) = delete;
    Server& operator=(Server const&) = delete;

    std::string open()
    {
        VaultServiceOptions options;
        options.data_dir = dir.path();
        options.database = dir / "store.db";
        options.log = &log;
        options.base_retry = 100ms;
        if (change)
            change(options);
        auto opened = VaultService::open(std::move(options));
        if (!opened)
            return opened.error();
        service = std::move(*opened);
        thread = std::thread{[this] { service->run(); }};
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
        if (!service)
            return;
        service->stop();
        thread.join();
        service.reset();
    }
    std::string place(std::int64_t realm, std::string where, Expansion expansion = Expansion::wotlk) const
    {
        auto const promise = std::make_shared<std::promise<std::string>>();
        auto future = promise->get_future();
        service->place_realm(realm, expansion, std::move(where),
            [promise](cm::expected<void, std::string> const& done) { promise->set_value(done ? std::string{} : done.error()); });
        BOOST_REQUIRE((future.wait_for(20s) == std::future_status::ready));
        return future.get();
    }
    // Before the start: the game itself will make them.
    void make(std::int64_t realm, std::int64_t account, std::vector<std::string> const& names, std::string const& file = "store.db") const
    {
        auto opened = open_database(dir / file, "test", 1);
        BOOST_REQUIRE(opened.has_value());
        BOOST_REQUIRE(put_realm(opened->db, {realm, Expansion::wotlk, {}}).value());
        for (auto const& name : names)
        {
            Character wanted;
            wanted.realm = realm;
            wanted.account = account;
            wanted.name = name;
            BOOST_REQUIRE(create_character(opened->db, wanted, {}, 1'800'000'000).has_value());
        }
    }

    admin::Result command(std::string const& name, json::object args = {}, std::chrono::milliseconds timeout = 30s) const
    {
        auto const answer = admin::ask(dir, admin::Service::store, {1, name, std::move(args)}, timeout);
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
    std::string names(json::object args = {}) const
    {
        std::string out;
        auto const listed = ok("char.list", std::move(args));
        for (auto const& one : listed.at("characters").as_array())
            out += std::string{one.at("name").as_string()} + " ";
        return out;
    }
    bool said(std::string_view words)
    {
        std::lock_guard const lock{mutex};
        return lines.contains(words);
    }

    cm::test::TempDir dir{"cm_vault_service"};
    std::mutex mutex;
    std::string lines;
    log::Log log;
    std::function<void(VaultServiceOptions&)> change;
    std::unique_ptr<VaultService> service;
    std::thread thread;
};

// A service that comes to the store by the link, with its own key: the login service, the relay.
struct Peer
{
    using Came = std::function<void(std::shared_ptr<link::Connection> const&)>; // at each connection, to listen

    Peer(link::KeyPair const& key, link::Fingerprint const& store_key, link::PeerRole role, std::uint16_t port, Came came = {})
    {
        auto tls = link::make_tls_context(key);
        BOOST_REQUIRE(tls.has_value());
        link::Reconnector::Options wanted;
        wanted.client.host = "127.0.0.1";
        wanted.client.port = port;
        wanted.client.server_key = store_key;
        wanted.client.name = "test";
        wanted.client.software = "test";
        wanted.client.server_role = link::PeerRole::store;
        wanted.client.role = role;
        wanted.client.transport = link::Transport::network;
        link = link::Reconnector::create(io.get_executor(), std::move(*tls), std::move(wanted));
        if (came)
            link->on_connected([came = std::move(came)](std::shared_ptr<link::Connection> connection) { came(connection); });
        link->start();
        thread = std::thread{[this] { io.run(); }};
    }
    ~Peer()
    {
        link->stop(link::GoodbyeReason::shutdown, "the test ends", 2s);
        thread.join();
    }
    Peer(Peer const&) = delete;
    Peer& operator=(Peer const&) = delete;

    template <class T>
    cm::expected<typename T::Reply, link::Error> ask(T const& message) const
    {
        BOOST_REQUIRE(eventually([this] { return link->connection() != nullptr; }));
        auto const promise = std::make_shared<std::promise<cm::expected<typename T::Reply, link::Error>>>();
        auto future = promise->get_future();
        link->connection()->request(message, [promise](cm::expected<typename T::Reply, link::Error> const& answer) { promise->set_value(answer); }, 20s);
        BOOST_REQUIRE((future.wait_for(30s) == std::future_status::ready));
        return future.get();
    }

    boost::asio::io_context io{1};
    std::shared_ptr<link::Reconnector> link;
    std::thread thread;
};

struct Faults // gone with the test, whatever happens
{
    Faults(store::vfs::Faults const& faults, fs::path const& where) { store::vfs::set_faults(faults, where); }
    ~Faults() { store::vfs::clear_faults(); }
    Faults(Faults const&) = delete;
    Faults& operator=(Faults const&) = delete;
};

} // namespace

BOOST_AUTO_TEST_CASE(a_new_one_is_empty_and_says_so)
{
    Server server;
    server.start();
    BOOST_TEST(fs::exists(server.dir / "store.db"));
    BOOST_TEST(server.refused("char.list").contains("no realm yet"));
    auto const status = server.ok("status");
    BOOST_TEST(status.at("realms").as_array().empty());
    BOOST_TEST(status.at("databases").as_array().size() == 1U);
    BOOST_TEST(status.at("database").at("schema").as_int64() == 14);
    BOOST_TEST(status.at("service").as_string() == "store");
    auto const brief = server.ok("status", {{"brief", true}});
    BOOST_TEST(brief.at("databases").as_array().size() == 1U);
    BOOST_TEST(std::string{brief.at("database").at("path").as_string()}.ends_with("store.db"));
    BOOST_TEST(!brief.at("database").as_object().contains("schema")); // not read
}

BOOST_AUTO_TEST_CASE(the_characters_by_their_commands)
{
    Server server;
    server.make(3, 7, {"Maria", "Marc", "Zed"});
    server.make(3, 8, {"Bea"});
    server.start();
    BOOST_TEST(server.names() == "Bea Marc Maria Zed "); // one realm: no need to name it
    BOOST_TEST(server.names({{"begins", "mar"}}) == "Marc Maria ");
    BOOST_TEST(server.names({{"account", 8}}) == "Bea ");
    BOOST_TEST(server.ok("char.count").at("characters").as_int64() == 4);
    auto const two = server.ok("char.list", {{"limit", 2}});
    BOOST_TEST(two.at("characters").as_array().size() == 2U);
    BOOST_TEST(two.at("more").as_bool());
    BOOST_TEST(!server.ok("char.list", {{"limit", 4}}).at("more").as_bool());

    // Reads leave the writer alone: it is the one that everybody shares.
    BOOST_TEST(server.ok("status").at("databases").at(0).at("committed").as_int64() == 0);

    auto const maria = server.ok("char.show", {{"character", "MARIA"}});
    auto const id = maria.at("id").as_int64();
    BOOST_TEST(maria.at("account").as_int64() == 7);
    BOOST_TEST(server.ok("char.show", {{"character", std::to_string(id)}}).at("name").as_string() == "Maria");
    BOOST_TEST(server.refused("char.show", {{"character", "Nobody"}}).starts_with("not_found"));

    BOOST_TEST(server.refused("char.rename", {{"character", "Maria"}, {"name", "bea"}}).starts_with("conflict"));
    BOOST_TEST(server.refused("char.rename", {{"character", "Maria"}, {"name", "B2"}}).starts_with("invalid_argument"));
    BOOST_TEST(server.ok("char.rename", {{"character", "Maria"}, {"name", "marie"}}).at("name").as_string() == "Marie");
    BOOST_TEST(server.names({{"begins", "mari"}}) == "Marie ");

    BOOST_TEST(json::serialize(server.ok("char.delete", {{"character", "Marie"}})).contains(std::format("restore {} ", id)));
    BOOST_TEST(server.names({{"begins", "mari"}}) == "");
    BOOST_TEST(server.names({{"deleted", true}}) == "Marie ");
    server.ok("char.reserve", {{"name", "Marie"}});
    BOOST_TEST(server.ok("char.reserved").at("names").as_array().size() == 1U);
    BOOST_TEST(server.refused("char.restore", {{"number", id}}).contains("reserved"));
    server.ok("char.release", {{"name", "Marie"}});
    BOOST_TEST(server.refused("char.release", {{"name", "Marie"}}).starts_with("not_found"));
    BOOST_TEST(server.ok("char.restore", {{"number", id}}).at("name").as_string() == "Marie");

    // Fewer allowed than it has: applied at once.
    server.ok("setting.set", {{"key", "characters.per_realm"}, {"value", "2"}});
    server.ok("char.delete", {{"character", "Zed"}});
    server.ok("setting.set", {{"key", "characters.per_realm"}, {"value", "1"}});
    auto const gone = server.ok("char.list", {{"deleted", true}}).at("characters").at(0);
    auto const zed = gone.at("id").as_int64();
    BOOST_TEST(gone.at("erase_at").as_int64() == gone.at("deleted_at").as_int64() + 30 * 86'400);
    BOOST_TEST(!server.ok("char.list").at("characters").at(0).as_object().contains("erase_at"));
    BOOST_TEST(server.ok("char.count").at("characters").as_int64() == static_cast<std::int64_t>(server.ok("char.list").at("characters").as_array().size())); // the living ones
    BOOST_TEST(server.refused("char.restore", {{"number", zed}}).contains("all the characters"));
    BOOST_TEST(server.said("command of"));

    server.stop();
    server.start();
    BOOST_TEST(server.names() == "Bea Marc Marie ");
    BOOST_TEST(server.ok("setting.get", {{"key", "characters.per_realm"}}).at("value").as_string() == "1");
}

BOOST_AUTO_TEST_CASE(several_realms_several_databases)
{
    Server server;
    server.make(1, 7, {"Maria"});
    server.start();
    BOOST_TEST(server.place(2, "beside.db", Expansion::tbc) == "");
    BOOST_TEST(server.refused("char.list").contains("which realm?"));
    BOOST_TEST(server.names({{"realm", 1}}) == "Maria ");
    BOOST_TEST(server.names({{"realm", 2}}) == "");
    BOOST_TEST(server.refused("char.list", {{"realm", 5}}).starts_with("not_found"));
    auto const status = server.ok("status");
    BOOST_TEST(status.at("realms").as_array().size() == 2U);
    BOOST_TEST(json::serialize(status.at("realms").at(1)).contains("beside.db"));
    BOOST_TEST(status.at("databases").as_array().size() == 2U);

    // One away: its realm says why, the other one goes on.
    server.stop();
    fs::remove(server.dir / "beside.db");
    std::ofstream{server.dir / "beside.db"} << "this is no database, and it is long enough to be read as one by whoever tries";
    server.start();
    BOOST_TEST(server.names({{"realm", 1}}) == "Maria ");
    BOOST_TEST(eventually([&] { return server.said("cannot be used, its realms wait"); }));
    BOOST_TEST(server.refused("char.list", {{"realm", 2}}).starts_with("unavailable"));
    BOOST_TEST(!server.ok("status").at("realms").at(1).at("ready").as_bool());
}

// Its thread never waits for a disk: the others are served, the status answers.
BOOST_AUTO_TEST_CASE(a_slow_disk_holds_nobody_else)
{
    Server server;
    server.make(1, 7, {"Maria"});
    server.start();
    fs::create_directories(server.dir / "slow");
    BOOST_TEST(server.place(2, "slow/two.db") == "");
    Faults const slow{{.sync_delay = 5s}, server.dir / "slow"};
    std::atomic<bool> slow_done{false};
    std::thread waits{[&] {
        (void)server.command("char.reserve", {{"name", "Slow"}, {"realm", 2}});
        slow_done = true;
    }};
    std::this_thread::sleep_for(50ms);
    BOOST_TEST(server.ok("char.reserve", {{"name", "Quick"}, {"realm", 1}}).at("reserved").as_bool());
    BOOST_TEST(server.names({{"realm", 1}}) == "Maria ");
    server.ok("setting.set", {{"key", "characters.per_realm"}, {"value", "5"}});
    BOOST_TEST(server.ok("status").at("databases").as_array().size() == 2U);
    BOOST_TEST(!slow_done); // none of these waited for it
    waits.join();
}

BOOST_AUTO_TEST_CASE(a_stuck_common_disk_leaves_the_status_and_the_settings_answered)
{
    Server server;
    server.make(1, 7, {"Maria"});
    server.start();
    Faults const slow{{.sync_delay = 2s}, server.dir.path()};
    std::thread waits{[&] { (void)server.command("setting.set", {{"key", "characters.per_realm"}, {"value", "5"}}); }};
    std::this_thread::sleep_for(50ms);
    auto const begin = std::chrono::steady_clock::now();
    BOOST_TEST(server.ok("status").as_object().contains("database"));
    BOOST_TEST(server.ok("setting.get", {{"key", "characters.per_realm"}}).at("value").as_string() == "10"); // not yet durable
    BOOST_TEST((std::chrono::steady_clock::now() - begin < 1500ms));
    waits.join();
    BOOST_TEST(server.ok("setting.get", {{"key", "characters.per_realm"}}).at("value").as_string() == "5");
}

// Many at once, over several connections: each gets its own answer, nothing is lost.
BOOST_AUTO_TEST_CASE(many_at_once)
{
    Server server;
    server.make(1, 7, {"Maria"});
    server.start();
    std::vector<std::thread> threads;
    std::atomic<int> done{0};
    for (int t = 0; t < 8; ++t)
        threads.emplace_back([&, t] {
            for (int i = 0; i < 25; ++i)
            {
                std::string const name{'N', static_cast<char>('a' + t), static_cast<char>('a' + i)};
                auto const answer = server.command("char.reserve", {{"name", name}});
                done += answer && answer->at("name").as_string() == name && !answer->at("already").as_bool() ? 1 : 0;
            }
        });
    for (auto& thread : threads)
        thread.join();
    BOOST_TEST(done == 200);
    BOOST_TEST(server.ok("char.reserved").at("names").as_array().size() == 200U);
    server.stop();
    server.start();
    BOOST_TEST(server.ok("char.reserved").at("names").as_array().size() == 200U);
}

BOOST_AUTO_TEST_CASE(what_prevents_a_start_is_named)
{
    Server server;
    std::ofstream{server.dir / "store.db"} << "this is no database, and it is long enough to be read as one by whoever tries";
    BOOST_TEST(server.open().contains("the database"));

    Server wrong;
    wrong.make(1, 7, {});
    {
        auto db = store::Database::open(wrong.dir / "store.db");
        BOOST_REQUIRE(db->exec("INSERT INTO setting (setting_key, value, updated_at) VALUES ('database.readers', 'many', 0)").has_value());
    }
    BOOST_TEST(wrong.open().contains("database.readers"));
}

// The threads are watched, and a base stuck elsewhere is no reason to end them all.
BOOST_AUTO_TEST_CASE(the_watchdog_looks_at_the_common_base_only)
{
    supervise::Watchdog watchdog;
    Server server{[&](VaultServiceOptions& options) {
        options.watchdog = &watchdog;
        options.limits = {.control = 5s, .writer = 400ms};
    }};
    server.start();
    BOOST_TEST(watchdog.size() == 2U);
    fs::create_directories(server.dir / "slow");
    BOOST_TEST(server.place(2, "slow/two.db") == "");
    BOOST_TEST(server.place(1, "") == "");
    {
        Faults const slow{{.sync_delay = 1500ms}, server.dir / "slow"};
        std::thread waits{[&] { (void)server.command("char.reserve", {{"name", "Slow"}, {"realm", 2}}); }};
        for (int i = 0; i < 10; ++i)
        {
            std::this_thread::sleep_for(100ms);
            BOOST_TEST(!watchdog.check().has_value());
        }
        waits.join();
    }
    std::optional<supervise::Watchdog::Stuck> stuck;
    {
        Faults const slow{{.sync_delay = 1500ms}, server.dir.path()};
        std::thread waits{[&] { (void)server.command("char.reserve", {{"name", "Slow"}, {"realm", 1}}); }};
        BOOST_TEST(eventually([&] { return (stuck = watchdog.check()).has_value(); }, 5s));
        waits.join();
    }
    BOOST_REQUIRE(stuck.has_value());
    BOOST_TEST(stuck->name == "database");
    server.stop();
    BOOST_TEST(watchdog.size() == 0U);
}

BOOST_AUTO_TEST_CASE(the_relay_asks_for_the_accounts_of_its_sessions_only)
{
    namespace msg = link::msg;
    auto const centre = link::KeyPair::generate().value();
    auto const login_key = link::KeyPair::generate().value();
    auto const relay_key = link::KeyPair::generate().value();
    auto const port = link::test::pick_port();
    Server server{[&](VaultServiceOptions& options) {
        options.door = DoorOptions{.listen = {boost::asio::ip::address_v4::loopback(), port}, .key = centre, .login = login_key.fingerprint(),
            .relay = relay_key.fingerprint(), .software = "test", .transport = link::Transport::network};
    }};
    server.make(3, 7, {"Maria"});
    server.make(3, 8, {"Bea"});
    server.start();
    Peer const from_login{login_key, centre.fingerprint(), link::PeerRole::login, port};
    Peer const from_relay{relay_key, centre.fingerprint(), link::PeerRole::relay, port};

    auto const list = [&](std::uint64_t session, std::uint32_t account) { return from_relay.ask(msg::CharacterList{.session = session, .realm = 3, .account = account}); };
    auto const refused = [](auto const& answer) { return !answer && answer.error().code == link::Errc::refused; };
    BOOST_TEST(refused(list(50, 7))); // the login service said nothing yet
    msg::SessionTable table;
    table.version = 1;
    table.full = true;
    table.opened.push_back({.relay = 1, .session = 50, .account = 7, .security = 0, .expansion = link::last_expansion, .client_family = "wotlk-3.3.5"});
    BOOST_REQUIRE(from_login.ask(table).has_value());

    auto const hers = list(50, 7);
    BOOST_REQUIRE(hers.has_value());
    BOOST_REQUIRE(hers->characters.size() == 1U);
    BOOST_TEST(hers->characters.front().identity.name == "Maria");
    // Of another account, or of a session that is not open: nothing is read, nothing is changed.
    BOOST_TEST(refused(list(50, 8)));
    BOOST_TEST(refused(list(51, 7)));
    auto const bea = static_cast<std::uint32_t>(server.ok("char.show", {{"character", "Bea"}}).at("id").as_int64());
    BOOST_TEST(refused(from_relay.ask(msg::CharacterDelete{.key = 1, .session = 50, .realm = 3, .account = 8, .character = bea})));
    BOOST_TEST(server.names() == "Bea Maria ");
    // All of them again, as the login service does when it comes back: those it does not name are over.
    table.version = 2;
    table.opened.front().session = 60;
    BOOST_REQUIRE(from_login.ask(table).has_value());
    BOOST_TEST(refused(list(50, 7)));
    BOOST_TEST(list(60, 7).has_value());
    // Closed: no more.
    BOOST_REQUIRE(from_login.ask(msg::SessionTable{.version = 3, .full = false, .opened = {}, .closed = {{.relay = 1, .session = 60}}}).has_value());
    BOOST_TEST(refused(list(60, 7)));
}

// What the clients keep here: the relay asks, for the sessions that are open, on the realm where it listed the characters.
BOOST_AUTO_TEST_CASE(the_store_keeps_what_the_clients_ask_it_to)
{
    namespace msg = link::msg;
    auto const centre = link::KeyPair::generate().value();
    auto const login_key = link::KeyPair::generate().value();
    auto const relay_key = link::KeyPair::generate().value();
    auto const port = link::test::pick_port();
    Server server{[&](VaultServiceOptions& options) {
        options.door = DoorOptions{.listen = {boost::asio::ip::address_v4::loopback(), port}, .key = centre, .login = login_key.fingerprint(),
            .relay = relay_key.fingerprint(), .software = "test", .transport = link::Transport::network};
    }};
    server.make(3, 7, {"Maria"});
    server.make(3, 8, {"Bea"});
    server.start();
    // A realm that has its own database, where the first character has the same number as Maria.
    BOOST_REQUIRE(server.place(5, "own.db").empty());
    server.stop();
    server.make(5, 7, {"Five"}, "own.db");
    server.start();
    BOOST_REQUIRE(eventually([&] { return server.command("char.show", {{"character", "Five"}, {"realm", 5}}).has_value(); })); // it opens by itself
    auto const number = [&](char const* name, int realm) {
        return static_cast<std::uint32_t>(server.ok("char.show", {{"character", name}, {"realm", realm}}).at("id").as_int64());
    };
    auto const maria = number("Maria", 3);
    BOOST_REQUIRE(number("Five", 5) == maria);
    Peer const from_login{login_key, centre.fingerprint(), link::PeerRole::login, port};
    Peer const from_relay{relay_key, centre.fingerprint(), link::PeerRole::relay, port};

    msg::SessionTable table{.version = 1, .full = true, .opened = {}, .closed = {}};
    for (auto const& [session, account] : {std::pair{50U, 7U}, {51U, 8U}})
        table.opened.push_back({.relay = 1, .session = session, .account = account, .security = 0, .expansion = link::last_expansion, .client_family = "wotlk-3.3.5"});
    auto const get = [&](std::uint64_t session, std::uint32_t account, std::uint32_t character, bool with_data = true) {
        return from_relay.ask(msg::ClientDataGet{.session = session, .account = account, .character = character, .account_slots = 0x15,
            .character_slots = 0xEA, .with_data = with_data});
    };
    std::uint64_t key = 100;
    auto const set = [&](std::uint64_t session, std::uint32_t account, std::uint32_t character, std::uint8_t slot, std::vector<std::uint8_t> data) {
        auto const size = static_cast<std::uint32_t>(data.size());
        return from_relay.ask(msg::ClientDataSet{.key = key++, .session = session, .account = account, .character = character, .slot = slot, .time = 5,
            .size = size, .digest = {1}, .data = std::move(data)});
    };
    auto const failed = [](auto const& answer, link::Errc code) { return !answer && answer.error().code == code; };
    auto const said = [](auto const& answer, msg::ClientDataResult result) { return answer && answer->result == result; };

    // The login service said nothing yet; then of the account only, until its characters were listed.
    BOOST_TEST(failed(get(50, 7, 0), link::Errc::refused));
    BOOST_TEST(failed(set(50, 7, 0, 2, {1}), link::Errc::refused));
    BOOST_REQUIRE(from_login.ask(table).has_value());
    BOOST_TEST(said(set(50, 7, 0, 2, {1, 2}), msg::ClientDataResult::ok));
    BOOST_TEST(get(50, 7, 0).value().entries.size() == 1U);
    BOOST_TEST(failed(get(50, 7, maria), link::Errc::unavailable));
    BOOST_TEST(failed(set(50, 7, maria, 5, {5}), link::Errc::unavailable));
    BOOST_REQUIRE(from_relay.ask(msg::CharacterList{.session = 50, .realm = 3, .account = 7}).has_value());
    BOOST_TEST(said(set(50, 7, maria, 5, {5}), msg::ClientDataResult::ok));
    auto const both = get(50, 7, maria).value().entries;
    BOOST_REQUIRE(both.size() == 2U);
    BOOST_TEST((both[0].data == std::vector<std::uint8_t>{1, 2}));
    BOOST_TEST(both[1].per_character);
    BOOST_TEST((both[1].data == std::vector<std::uint8_t>{5}));
    BOOST_TEST(get(50, 7, maria, false).value().entries[1].data.empty());
    // Another's.
    BOOST_TEST(failed(get(50, 8, 0), link::Errc::refused));
    BOOST_TEST(said(set(50, 7, number("Bea", 3), 5, {5}), msg::ClientDataResult::not_yours));

    // The same key again: the same answer, and nothing is done.
    msg::ClientDataSet once{.key = 7000, .session = 50, .account = 7, .character = 0, .slot = 4, .time = 5, .size = 1, .digest = {1}, .data = {1}};
    BOOST_TEST(said(from_relay.ask(once), msg::ClientDataResult::ok));
    once.data = {2};
    BOOST_TEST(said(from_relay.ask(once), msg::ClientDataResult::ok));
    BOOST_TEST((get(50, 7, 0).value().entries.at(1).data == std::vector<std::uint8_t>{1}));

    BOOST_TEST(from_relay.ask(msg::TutorialsGet{.session = 50, .account = 7}).value().bits.empty());
    BOOST_TEST(said(from_relay.ask(msg::TutorialsSet{.key = 1, .session = 50, .account = 7, .bits = {4, 0}}), msg::ClientDataResult::ok));
    BOOST_TEST((from_relay.ask(msg::TutorialsGet{.session = 50, .account = 7}).value().bits == std::vector<std::uint8_t>{4}));
    BOOST_TEST(failed(from_relay.ask(msg::TutorialsGet{.session = 50, .account = 8}), link::Errc::refused));

    // The login service comes back and tells of all the sessions again: this one is still on its realm.
    table.version = 2;
    BOOST_REQUIRE(from_login.ask(table).has_value());
    BOOST_TEST(get(50, 7, maria).value().entries.size() == 3U);
    // The same number, on the realm that has its own database: the character of there, and the same account.
    table.opened.front().session = 60;
    table.version = 3;
    BOOST_REQUIRE(from_login.ask(table).has_value());
    BOOST_TEST(failed(get(50, 7, 0), link::Errc::refused));
    BOOST_REQUIRE(from_relay.ask(msg::CharacterList{.session = 60, .realm = 5, .account = 7}).has_value());
    BOOST_TEST(get(60, 7, maria).value().entries.size() == 2U);
    BOOST_TEST(said(set(60, 7, maria, 7, {7}), msg::ClientDataResult::ok));

    // The account is erased: nothing is left, in either database.
    BOOST_REQUIRE(from_login.ask(msg::SessionTable{.version = 4, .full = false, .opened = {}, .closed = {{.relay = 1, .session = 60}}}).has_value());
    BOOST_TEST(eventually([&] { return from_login.ask(msg::AccountErase{.account = 7}).value().done; }));
    BOOST_TEST(said(set(51, 8, 0, 2, {1}), msg::ClientDataResult::ok));
    for (auto const* const file : {"store.db", "own.db"})
    {
        auto db = store::Database::open(server.dir / file, {.create = false});
        BOOST_REQUIRE(db.has_value());
        BOOST_TEST(db->scalar_int64("SELECT count(*) FROM character_client_data").value().value_or(-1) == 0);
        BOOST_TEST(db->scalar_int64("SELECT count(*) FROM account_client_data WHERE account_id = 7").value().value_or(-1) == 0);
        BOOST_TEST(db->scalar_int64("SELECT count(*) FROM account_tutorial").value().value_or(-1) == 0);
    }
}

namespace
{

// A store with its door, the login service, the relay and the social service, which notes all it is told.
struct Services
{
    Services()
    {
        server.make(3, 7, {"Maria", "Bea"});
        server.make(3, 8, {"Zed", "Kim"});
        server.start();
        login.emplace(login_key, centre.fingerprint(), link::PeerRole::login, port);
        relay.emplace(relay_key, centre.fingerprint(), link::PeerRole::relay, port, [this](std::shared_ptr<link::Connection> const& connection) {
            connection->on<link::msg::TicketAlert>([this](link::msg::TicketAlert one) { note(relayed, std::move(one)); });
        });
        come();
    }

    void come()
    {
        social.emplace(social_key, centre.fingerprint(), link::PeerRole::social, port, [this](std::shared_ptr<link::Connection> const& connection) {
            connection->on<link::msg::ContactGone>([this](link::msg::ContactGone one) { note(contacts, std::move(one)); });
            connection->on<link::msg::GroupChanged>([this](link::msg::GroupChanged one) { note(groups, std::move(one)); });
            connection->on<link::msg::GuildChanged>([this](link::msg::GuildChanged one) { note(guilds, std::move(one)); });
            connection->on<link::msg::TicketAlert>([this](link::msg::TicketAlert one) { note(tickets, std::move(one)); });
        });
    }
    template <class T>
    void note(std::vector<T>& where, T one)
    {
        std::lock_guard const lock{mutex};
        where.push_back(std::move(one));
    }
    template <class T>
    std::vector<T> heard(std::vector<T> const& what)
    {
        std::lock_guard const lock{mutex};
        return what;
    }
    std::uint32_t number(char const* name) const
    {
        return static_cast<std::uint32_t>(server.ok("char.show", {{"character", name}}).at("id").as_int64());
    }

    link::KeyPair centre = link::KeyPair::generate().value();
    link::KeyPair login_key = link::KeyPair::generate().value();
    link::KeyPair relay_key = link::KeyPair::generate().value();
    link::KeyPair social_key = link::KeyPair::generate().value();
    std::uint16_t port = link::test::pick_port();
    Server server{[this](VaultServiceOptions& options) {
        options.door = DoorOptions{.listen = {boost::asio::ip::address_v4::loopback(), port}, .key = centre, .login = login_key.fingerprint(),
            .relay = relay_key.fingerprint(), .social = social_key.fingerprint(), .software = "test", .transport = link::Transport::network};
        options.writer.retry_interval = 20ms;
    }};
    std::mutex mutex;
    std::vector<link::msg::ContactGone> contacts;
    std::vector<link::msg::GroupChanged> groups;
    std::vector<link::msg::GuildChanged> guilds;
    std::vector<link::msg::TicketAlert> tickets;
    std::vector<link::msg::TicketAlert> relayed; // those that the relay hears
    std::optional<Peer> login;
    std::optional<Peer> relay;
    std::optional<Peer> social;
};

} // namespace

// The relay asks for the sessions that are open; the game masters by the commands. The social service and the relay hear of each change.
BOOST_AUTO_TEST_CASE(the_tickets_of_the_players_and_the_commands_of_the_game_masters)
{
    namespace msg = link::msg;
    Services s;
    auto& server = s.server;
    auto const maria = s.number("Maria");
    msg::TicketCreate wanted{.key = 1, .session = 50, .account = 7, .character = maria, .category = 0, .map = 530, .x = 1, .y = 2, .z = 3, .text = "help"};
    auto const query = msg::TicketQuery{.session = 50, .account = 7, .character = maria};
    BOOST_TEST((s.relay->ask(wanted).error().code == link::Errc::refused)); // no such session
    BOOST_TEST((s.relay->ask(query).error().code == link::Errc::refused));
    msg::SessionTable table;
    table.version = 1;
    table.full = true;
    for (auto const& [session, account] : {std::pair{50U, 7U}, {51U, 8U}})
        table.opened.push_back({.relay = 1, .session = session, .account = account, .security = 0, .expansion = link::last_expansion, .client_family = "wotlk-3.3.5"});
    BOOST_REQUIRE(s.login->ask(table).has_value());
    BOOST_TEST((s.relay->ask(query).error().code == link::Errc::unavailable)); // on which realm is not known yet
    for (auto const& [session, account] : {std::pair{50U, 7U}, {51U, 8U}})
        BOOST_REQUIRE(s.relay->ask(msg::CharacterList{.session = session, .realm = 3, .account = account}).has_value());

    auto const opened = s.relay->ask(wanted).value();
    BOOST_REQUIRE((opened.result == msg::TicketResult::ok));
    BOOST_TEST((s.relay->ask(wanted).value() == opened)); // the same key
    BOOST_TEST(s.heard(s.tickets).size() == 1U);          // told before the answer, and once
    BOOST_TEST(s.heard(s.tickets).front().author_name == "Maria");
    BOOST_TEST(s.relay->ask(query)->ticket.text == "help");
    // Not one of the account of that session.
    BOOST_TEST(!s.relay->ask(msg::TicketQuery{.session = 51, .account = 8, .character = maria})->found);
    BOOST_TEST((s.relay->ask(msg::TicketEdit{.key = 2, .session = 51, .account = 8, .character = maria, .verb = msg::TicketVerb::abandon, .text = {}})->result ==
        msg::TicketResult::not_found));

    auto const listed = server.ok("ticket.list").at("tickets").as_array();
    BOOST_REQUIRE(listed.size() == 1U);
    BOOST_TEST(listed.at(0).at("character").as_string() == "Maria");
    BOOST_TEST(listed.at(0).at("state").as_string() == "open");
    json::object const its{{"number", std::int64_t{opened.ticket}}};
    auto const with = [&](std::string const& key, json::value value) {
        auto out = its;
        out[key] = std::move(value);
        return out;
    };
    BOOST_TEST(server.ok("ticket.show", its).at("account").as_int64() == 7);
    BOOST_TEST(server.refused("ticket.show", {{"number", 999}}).starts_with("not_found"));
    BOOST_TEST(server.ok("ticket.assign", with("account", 12)).at("assignee").as_int64() == 12);
    BOOST_TEST(server.ok("ticket.assign", with("account", 0)).at("assignee").is_null());
    BOOST_TEST(server.ok("ticket.note", with("text", "a bug")).at("notes").as_string() == "a bug");
    BOOST_TEST(server.ok("ticket.close", with("answer", "Done.")).at("state").as_string() == "answered");
    BOOST_TEST(server.ok("ticket.list").at("tickets").as_array().empty());
    BOOST_TEST(server.ok("ticket.list", {{"all", true}}).at("tickets").as_array().size() == 1U);
    BOOST_TEST(s.relay->ask(query)->ticket.answer == "Done.");
    BOOST_TEST(server.ok("ticket.close", its).at("state").as_string() == "closed");
    BOOST_TEST(server.refused("ticket.close", its).starts_with("conflict"));
    BOOST_TEST(!s.relay->ask(query)->found);

    using Change = msg::TicketChange;
    BOOST_REQUIRE(eventually([&] { return s.heard(s.relayed).size() == 4 && s.heard(s.tickets).size() == 5; }));
    std::vector<Change> changes;
    for (auto const& one : s.heard(s.relayed))
    {
        BOOST_TEST(one.author == maria);
        BOOST_TEST(int{one.realm} == 3);
        changes.push_back(one.change);
    }
    BOOST_TEST((changes == std::vector{Change::taken, Change::taken, Change::answered, Change::closed}));
}

// Friends and ignored: written, read, and told when somebody is gone, whoever did it: an administrator, or a player.
BOOST_AUTO_TEST_CASE(the_social_service_and_the_lists_of_friends)
{
    namespace msg = link::msg;
    Services s;
    auto const maria = s.number("Maria");
    auto const bea = s.number("Bea");
    auto const zed = s.number("Zed");
    auto const kim = s.number("Kim");
    Server& server = s.server;
    Peer const& social = *s.social;
    Peer const& from_relay = *s.relay;
    Peer const& from_login = *s.login;
    auto const heard = [&] { return s.heard(s.contacts); };
    for (auto const contact : {bea, zed, kim})
    {
        auto const written = social.ask(msg::ContactWrite{.realm = 3, .character = maria, .contact = contact, .name = {}, .note = "n"});
        BOOST_REQUIRE(written.has_value());
        BOOST_TEST((written->status == msg::ContactWriteStatus::done));
    }
    BOOST_TEST(server.ok("status").at("social").as_string() == "connected");
    auto const list = social.ask(msg::ContactsLoad{.realm = 3, .characters = {maria}});
    BOOST_REQUIRE(list.has_value());
    BOOST_TEST(list->lists.at(0).contacts.size() == 3U);
    auto const nowhere = social.ask(msg::ContactsLoad{.realm = 9, .characters = {maria}});
    BOOST_TEST((!nowhere && nowhere.error().code == link::Errc::unavailable));
    // The relay does not ask that.
    BOOST_TEST(!from_relay.ask(msg::ContactsLoad{.realm = 3, .characters = {maria}}).has_value());

    server.ok("char.rename", {{"character", "Bea"}, {"name", "Bia"}});
    server.ok("char.delete", {{"character", "Zed"}});
    BOOST_REQUIRE(from_login.ask(msg::SessionTable{.version = 1, .full = true, .opened = {{.relay = 1, .session = 50, .account = 8, .security = 0,
        .expansion = link::last_expansion, .client_family = "wotlk-3.3.5"}}, .closed = {}}).has_value());
    server.ok("char.ask_name", {{"character", "Kim"}});
    BOOST_REQUIRE(from_relay.ask(msg::CharacterRename{.key = 1, .session = 50, .realm = 3, .account = 8, .character = kim, .name = "Kam", .declined_names = {}}).has_value());
    BOOST_REQUIRE(from_relay.ask(msg::CharacterDelete{.key = 2, .session = 50, .realm = 3, .account = 8, .character = kim}).has_value());
    BOOST_REQUIRE(eventually([&] { return heard().size() >= 4; }));
    std::vector<msg::ContactGone> const expected{{3, bea, msg::ContactGoneReason::renamed, "Bia", {maria}}, {3, zed, msg::ContactGoneReason::deleted, "", {maria}},
        {3, kim, msg::ContactGoneReason::renamed, "Kam", {maria}}, {3, kim, msg::ContactGoneReason::deleted, "", {maria}}};
    BOOST_TEST((heard() == expected));
    BOOST_TEST(social.ask(msg::ContactsLoad{.realm = 3, .characters = {maria}})->lists.at(0).contacts.size() == 1U);

    // A disk that refuses: the answer says it, and nothing was written.
    {
        Faults const broken{{.fail_write = true}, server.dir.path()};
        auto const refused = social.ask(msg::ContactWrite{.realm = 3, .character = maria, .verb = msg::ContactWriteVerb::set_ignore, .contact = bea, .name = {}, .note = {}});
        BOOST_TEST((!refused || refused->status == msg::ContactWriteStatus::unavailable));
    }
}

// A change of a group: told before it is answered, done once for its key, and not at all while the disk refuses.
BOOST_AUTO_TEST_CASE(the_social_service_and_the_groups)
{
    namespace msg = link::msg;
    Services s;
    BOOST_TEST(!s.relay->ask(msg::GroupEdit{.key = 1, .realm = 3}).has_value()); // not the relay's to ask
    auto const maria = s.number("Maria");
    auto const bea = s.number("Bea");
    auto const zed = s.number("Zed");
    msg::GroupEdit const create{.key = 10, .realm = 3, .op = msg::GroupOp::create, .actor = maria, .target = bea};
    auto const made = s.social->ask(create);
    BOOST_REQUIRE(made.has_value());
    BOOST_REQUIRE((made->result == msg::GroupResult::ok));
    BOOST_TEST(s.heard(s.groups).size() == 2U); // already
    BOOST_TEST((s.social->ask(create).value() == *made)); // its answer was lost
    BOOST_TEST(s.heard(s.groups).size() == 2U);

    // Its link fell, it comes back, and asks again: the same.
    s.social.reset();
    s.come();
    BOOST_TEST((s.social->ask(create).value() == *made));
    auto const mirrors = [&] { return s.social->ask(msg::MirrorLoad{.realm = 3, .characters = {maria, zed}, .groups = {{made->group, 1}}, .guilds = {}}).value(); };
    BOOST_TEST(mirrors().profiles.at(0).group == made->group);
    BOOST_TEST(mirrors().profiles.at(1).group == 0U);
    BOOST_TEST(mirrors().groups.at(0).members.size() == 2U);

    msg::GroupEdit const join{.key = 11, .realm = 3, .group = made->group, .version = 2, .op = msg::GroupOp::join, .actor = maria, .target = zed};
    {
        Faults const refuses{{.fail_write = true}, s.server.dir.path()};
        auto const answer = s.social->ask(join);
        BOOST_TEST((!answer && link::is_temporary(answer.error().code)));
        BOOST_TEST(s.heard(s.groups).size() == 2U);
    }
    BOOST_TEST(eventually([&] { // the same key, once the disk is well
        auto const answer = s.social->ask(join);
        return answer && answer->result == msg::GroupResult::ok;
    }));
    BOOST_TEST(s.heard(s.groups).size() == 3U);

    // The store starts again and has forgotten the keys: the version says that it was done.
    s.server.stop();
    s.server.start();
    BOOST_REQUIRE(eventually([&] { return s.social->ask(msg::MirrorLoad{.realm = 3, .characters = {}, .groups = {}, .guilds = {}}).has_value(); }));
    BOOST_TEST((s.social->ask(join)->result == msg::GroupResult::version_conflict));
    BOOST_TEST((s.social->ask(create)->result == msg::GroupResult::already_in_group));

    // By an administrator: who is deleted leaves, who has another name is told.
    auto const before = s.heard(s.groups).size();
    s.server.ok("char.rename", {{"character", "Bea"}, {"name", "Bia"}});
    s.server.ok("char.delete", {{"character", "Maria"}});
    BOOST_REQUIRE(eventually([&] { return s.heard(s.groups).size() == before + 3; }));
    auto const told = s.heard(s.groups);
    BOOST_TEST((told[before].change == msg::GroupChange::renamed));
    BOOST_TEST((told[before + 1].change == msg::GroupChange::left));
    BOOST_TEST((told[before + 2].change == msg::GroupChange::leader));
    BOOST_TEST(told[before + 2].character == bea);
    BOOST_TEST(told[before + 2].version == 6U);
}

// The rules of the game: no realm is needed; the original stays beside what is changed.
BOOST_AUTO_TEST_CASE(the_rules_by_their_commands)
{
    Server server;
    server.start();
    json::object const distance{{"name", "duel.leave_distance"}};
    auto const with = [&](std::string_view key, json::value value) {
        auto out = distance;
        out[key] = std::move(value);
        return out;
    };
    auto const value_for = [&](std::int64_t realm) { return server.ok("rule.show", with("realm", realm)).at("value").as_int64(); };
    BOOST_TEST(server.ok("rule.list").at("rules").as_array().size() >= 5U);
    BOOST_TEST(server.ok("rule.list", {{"begins", "duel.r"}}).at("rules").as_array().size() == 2U);
    BOOST_TEST(server.ok("rule.set", with("value", "100")).at("value").as_int64() == 100);
    auto for_one = with("value", "72.5");
    for_one["realm"] = 2;
    BOOST_TEST(server.ok("rule.set", for_one).at("value").as_string() == "72.5");
    BOOST_TEST(value_for(1) == 100);
    auto const shown = server.ok("rule.show", distance);
    BOOST_TEST(shown.at("original").as_int64() == 50);
    BOOST_TEST(shown.at("changes").as_array().size() == 2U);
    BOOST_TEST(server.ok("rule.reset", with("realm", 2)).at("value").as_int64() == 100);
    BOOST_TEST(server.ok("rule.reset", distance).at("value").as_int64() == 50);
    BOOST_TEST(server.ok("rule.show", distance).at("changes").as_array().empty());
    for (std::string const wrong : {"4", "501", "far", "", " 60", "1e999", "nan"})
        BOOST_TEST(server.refused("rule.set", with("value", json::value(wrong))).starts_with("invalid_argument"), wrong);
    BOOST_TEST(server.refused("rule.show", {{"name", "no.such"}}).starts_with("not_found"));
}

// An administrator makes a guild; the social service hears it, and asks for the changes.
BOOST_AUTO_TEST_CASE(the_guilds_by_their_commands_and_by_the_social_service)
{
    namespace msg = link::msg;
    Services s;
    auto& server = s.server;
    BOOST_TEST(s.social->ask(msg::ContactsLoad{.realm = 3, .characters = {}}).has_value()); // it is there
    auto const made = server.ok("guild.create", {{"guild", "Les Gardiens"}, {"leader", "maria"}});
    auto const guild = static_cast<std::uint32_t>(made.at("id").as_int64());
    BOOST_TEST(made.at("leader").as_string() == "Maria");
    BOOST_TEST(server.refused("guild.create", {{"guild", "les gardiens"}, {"leader", "Bea"}}).starts_with("conflict: this name"));
    BOOST_TEST(server.refused("guild.create", {{"guild", "Others"}, {"leader", "Maria"}}).starts_with("conflict: leader"));
    BOOST_TEST(server.refused("guild.create", {{"guild", "Others"}, {"leader", "Nobody"}}).starts_with("not_found"));
    BOOST_TEST(server.refused("guild.create", {{"guild", " "}, {"leader", "Bea"}}).starts_with("invalid_argument"));
    BOOST_REQUIRE(eventually([&] { return s.heard(s.guilds).size() == 1; }));
    BOOST_TEST(s.heard(s.guilds).front().version == 1U);

    auto const maria = s.number("Maria");
    auto const bea = s.number("Bea");
    msg::GuildEdit const join{.key = 5, .realm = 3, .guild = guild, .version = 1, .op = msg::GuildOp::join, .actor = maria, .target = bea, .text = {}};
    auto const joined = s.social->ask(join);
    BOOST_REQUIRE(joined.has_value());
    BOOST_TEST((*joined == msg::GuildEditResult{msg::GuildResult::ok, 2}));
    BOOST_TEST(s.heard(s.guilds).size() == 2U); // told before the answer
    BOOST_TEST((s.social->ask(join).value() == *joined));
    BOOST_TEST(s.heard(s.guilds).size() == 2U);
    BOOST_TEST(s.social->ask(msg::GuildLogQuery{.realm = 3, .guild = guild})->entries.size() == 2U);
    auto const mirrors = s.social->ask(msg::MirrorLoad{.realm = 3, .characters = {bea}, .groups = {}, .guilds = {{guild, 0}}}).value();
    BOOST_TEST(mirrors.profiles.at(0).guild == guild);
    BOOST_TEST(mirrors.guilds.at(0).members.size() == 2U);

    BOOST_TEST(server.ok("guild.list").at("guilds").at(0).at("members").as_int64() == 2);
    auto const shown = server.ok("guild.show", {{"guild", "LES gardiens"}});
    BOOST_TEST(shown.at("leader").as_string() == "Maria");
    BOOST_TEST(shown.at("members").at(1).at("name").as_string() == "Bea");
    BOOST_TEST(server.ok("guild.show", {{"guild", std::to_string(guild)}}).at("name").as_string() == "Les Gardiens");
    BOOST_TEST(server.refused("guild.show", {{"guild", "Nothing"}}).starts_with("not_found"));
    BOOST_TEST(server.refused("guild.show", {{"guild", "77"}}).starts_with("not_found"));
    server.ok("char.delete", {{"character", "Maria"}});
    BOOST_TEST(server.ok("guild.show", {{"guild", "Les Gardiens"}}).at("leader").as_string() == "Bea");
    server.ok("guild.disband", {{"guild", "Les Gardiens"}});
    BOOST_TEST(server.ok("guild.list").at("guilds").as_array().empty());
    BOOST_REQUIRE(eventually([&] { return s.heard(s.guilds).size() == 6; })); // leader, rank, left, disbanded
    BOOST_TEST((s.heard(s.guilds).back().change == msg::GuildChange::disbanded));
}

namespace
{

struct WithLogin
{
    link::KeyPair centre = link::KeyPair::generate().value();
    link::KeyPair login_key = link::KeyPair::generate().value();
    std::uint16_t port = link::test::pick_port();
    Server server{[this](VaultServiceOptions& options) {
        options.door = DoorOptions{.listen = {boost::asio::ip::address_v4::loopback(), port}, .key = centre, .login = login_key.fingerprint(), .relay = {},
            .software = "test", .transport = link::Transport::network};
        options.old_mail_every = 200ms;
    }};
    std::mutex mutex;
    std::map<int, int> counts; // by realm, of the account 7
    std::optional<Peer> login;

    void come()
    {
        login.emplace(login_key, centre.fingerprint(), link::PeerRole::login, port, [this](std::shared_ptr<link::Connection> const& connection) {
            connection->on<link::msg::CharacterCounts>([this](link::msg::CharacterCounts const& told) {
                std::lock_guard const lock{mutex};
                for (auto const& one : told.counts)
                    if (one.account == 7)
                        counts[one.realm] = one.count;
            });
        });
    }
    link::msg::AccountErased erase(std::uint32_t account) { return login->ask(link::msg::AccountErase{.account = account}).value(); }
    bool counted(std::map<int, int> const& wanted)
    {
        return eventually([&] {
            std::lock_guard const lock{mutex};
            return counts == wanted;
        });
    }
    std::int64_t left(std::string const& file, std::string_view where = "1 = 1")
    {
        auto db = store::Database::open(server.dir / file, {.create = false});
        BOOST_REQUIRE(db.has_value());
        return db->scalar_int64(std::format("SELECT count(*) FROM character_identity WHERE {}", where)).value().value_or(-1);
    }
};

} // namespace

// On every realm, in every database; one that does not answer holds back the account, not the other realms.
BOOST_FIXTURE_TEST_CASE(all_the_characters_of_an_account_are_erased, WithLogin)
{
    std::vector<std::string> many;
    for (char c = 'a'; c < 'a' + 23; ++c)
        many.push_back(std::string{"Many"} + c);
    for (auto const& name : many) // more than an account may have at once: most were deleted
    {
        server.make(3, 7, {name});
        auto db = open_database(server.dir / "store.db", "test", 1);
        BOOST_REQUIRE(db->db.exec("UPDATE character_identity SET deleted_at = 1900000000 WHERE name <> 'Manya'").has_value());
        BOOST_REQUIRE(db->db.exec("DELETE FROM character_name WHERE character_id IN (SELECT character_id FROM character_identity WHERE deleted_at IS NOT NULL)")
                          .has_value());
    }
    server.make(3, 8, {"Bea"});
    server.make(4, 7, {"Four", "Fourth"});
    server.start();
    BOOST_REQUIRE(server.place(5, "own.db").empty());
    server.stop();
    server.make(5, 7, {"Five"}, "own.db");
    fs::rename(server.dir / "own.db", server.dir / "away.db");
    std::ofstream{server.dir / "own.db"} << "not a database, for now";
    server.start();
    come();
    BOOST_TEST(counted({{3, 1}, {4, 2}}));

    auto const partly = erase(7);
    BOOST_TEST(!partly.done);
    BOOST_TEST(partly.why_not.starts_with("the database of realm 5: "), partly.why_not);
    BOOST_TEST(partly.characters == 25U);
    BOOST_TEST(counted({{3, 0}, {4, 0}}));
    BOOST_TEST(left("store.db") == 1); // Bea
    fs::remove(server.dir / "own.db");
    fs::rename(server.dir / "away.db", server.dir / "own.db");
    BOOST_TEST(eventually([&] { return erase(7).done; }));
    BOOST_TEST(left("own.db") == 0);
    BOOST_TEST(counted({{3, 0}, {4, 0}, {5, 0}}));
    auto const again = erase(7);
    BOOST_TEST(again.done);
    BOOST_TEST(again.characters == 0U);
    BOOST_TEST(erase(99).done);
    BOOST_TEST(server.names({{"realm", 3}}) == "Bea ");
}

BOOST_FIXTURE_TEST_CASE(not_while_its_player_is_there, WithLogin)
{
    server.make(3, 7, {"Maria"});
    server.start();
    come();
    link::msg::SessionTable table{.version = 1, .full = true, .opened = {}, .closed = {}};
    table.opened.push_back({.relay = 1, .session = 50, .account = 7, .security = 0, .expansion = Expansion::wotlk, .client_family = "wotlk-3.3.5a"});
    BOOST_REQUIRE(login->ask(table).has_value());
    BOOST_TEST(erase(7).why_not == "its player is still connected");
    BOOST_TEST(left("store.db") == 1);
    BOOST_REQUIRE(login->ask(link::msg::SessionTable{.version = 2, .full = false, .opened = {}, .closed = {{.relay = 1, .session = 50}}}).has_value());
    BOOST_TEST(erase(7).done);
    BOOST_TEST(left("store.db") == 0);
}

// By the clock, or at once when an administrator says so.
BOOST_FIXTURE_TEST_CASE(deleted_characters_are_erased_in_the_end, WithLogin)
{
    server.make(3, 7, {"Old", "Older", "Young", "Alive"});
    auto const now = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    {
        auto opened = open_database(server.dir / "store.db", "test", 1);
        News news;
        for (auto const& [name, days] : {std::pair{"Old", 31}, {"Older", 400}, {"Young", 29}})
        {
            auto const id = find_character(opened->db, 3, std::string_view{name}).value().id;
            BOOST_REQUIRE(delete_character(opened->db, news, 3, id, now - std::int64_t{days} * 86'400).has_value());
        }
    }
    server.start();
    BOOST_TEST(eventually([&] { return left("store.db") == 2; }));
    BOOST_TEST(eventually([&] { return server.said("realm 3: 2 characters are erased for good"); }));
    BOOST_TEST(server.said("realm 3: 2 characters were deleted more than 30 days ago: they are erased for good, a few at a time"));
    std::this_thread::sleep_for(500ms);
    BOOST_TEST(server.names({{"deleted", true}}) == "Young ");

    auto const young = server.ok("char.list", {{"deleted", true}}).at("characters").at(0).at("id").as_int64();
    auto const alive = server.ok("char.show", {{"character", "Alive"}}).at("id").as_int64();
    BOOST_TEST(server.refused("char.erase", {{"number", young}}).starts_with("invalid_argument"));
    BOOST_TEST(server.refused("char.erase", {{"number", young}, {"yes", false}}).starts_with("invalid_argument"));
    BOOST_TEST(server.refused("char.erase", {{"number", alive}, {"yes", true}}).contains("not deleted"));
    BOOST_TEST(server.ok("char.erase", {{"number", young}, {"yes", true}}).at("name").as_string() == "Young");
    BOOST_TEST(server.refused("char.restore", {{"number", young}}).starts_with("not_found"));
    BOOST_TEST(server.names({{"deleted", true}}).empty());
    BOOST_TEST(server.names() == "Alive ");

    server.ok("char.delete", {{"character", "Alive"}});
    BOOST_TEST(server.names({{"deleted", true}}) == "Alive ");
    server.ok("char.restore", {{"number", alive}});
    BOOST_TEST(server.names() == "Alive ");
}
