// SPDX-License-Identifier: MIT
// The relay between a real login service and a real store service, each on its thread and on real files, and game clients that say
// what the real ones say. Each service can fall and come back; what the store answers can be lost on its way.
#pragma once

#include "login/db/Database.h"
#include "login/db/Settings.h"
#include "login/server/LoginService.h"
#include "relay/Relay.h"
#include "relay/tests/Player.h"
#include "vault/server/VaultService.h"

#include <cm/admin/Client.h>
#include <cm/link/test/FaultProxy.h>
#include <cm/link/test/Ports.h>
#include <cm/log/Log.h>
#include <cm/test/TempDir.h>

#include <boost/asio/io_context.hpp>
#include <boost/asio/post.hpp>
#include <boost/json/serialize.hpp>
#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace cm::relay::test
{

namespace asio = boost::asio;
namespace json = boost::json;
using namespace std::chrono_literals;

inline bool eventually(std::function<bool()> const& condition, std::chrono::milliseconds timeout = 20s)
{
    auto const until = std::chrono::steady_clock::now() + timeout;
    while (!condition())
    {
        if (std::chrono::steady_clock::now() >= until)
            return false;
        std::this_thread::sleep_for(5ms);
    }
    return true;
}

// Humans, warriors and mages; orcs of 2.4.3, for who has the expansion.
inline std::shared_ptr<Creation const> small_creation(std::string const& places = "* * * 1 0 12 -8949.95 -132.493 83.5312 0 9")
{
    using namespace gamedata;
    std::vector<CharacterData> all;
    for (auto const version : versions)
    {
        CharacterData one;
        one.version = version;
        one.races = Table<ChrRace>{{{.id = 1, .flags = 12}, {.id = 2, .flags = 12, .required_expansion = 1}}};
        one.classes = Table<ChrClass>{{{.id = 1}, {.id = 2}, {.id = 8}}};
        one.combinations = Table<CharBaseInfo>{{{0, 1, 1}, {1, 1, 8}, {2, 2, 1}, {3, 1, 2}}};
        auto const ours = static_cast<std::uint8_t>(version == Expansion::wotlk ? 17 : 0);
        std::vector<CharSection> sections;
        for (std::uint8_t const race : {std::uint8_t{1}, std::uint8_t{2}})
            for (auto const part : {CharSection::Part::skin, CharSection::Part::face, CharSection::Part::hair})
                for (std::uint8_t color = 0; color < 3; ++color)
                    sections.push_back({.id = static_cast<std::uint32_t>(sections.size() + 1), .race = race, .sex = 0, .part = part, .variation = 0, .color = color, .flags = ours});
        one.sections = Table<CharSection>{std::move(sections)};
        one.facial_hairs = Table<CharacterFacialHairStyle>{{{0, 1, 0, 0}, {1, 2, 0, 0}}};
        CharStartOutfit outfit{.id = 1, .race = 1, .class_id = 1, .sex = 0};
        outfit.items = {38, 39, 6948};
        outfit.displays = {9891, 9892, 0};
        outfit.inventory_types = {4, 7, 0};
        one.outfits = Table<CharStartOutfit>{{outfit}};
        all.push_back(std::move(one));
    }
    return Creation::of(std::move(all), StartPlaces::parse(places).value());
}

class Bench
{
public:
    struct Wanted
    {
        RelayTimes times{.proof = 10s, .answer = 0ms, .opening = 15s, .screen = 20s, .request = 8s, .again = 20ms, .silent = 120s, .idle = 900s, .port = 100ms, .sweep = 50ms};
        std::map<std::string, std::string> settings{};
        std::string places = "* * * 1 0 12 -8949.95 -132.493 83.5312 0 9";
        bool with_creation = true;
        bool exempt_loopback = true;
        std::vector<Expansion> realms{Expansion::classic, Expansion::tbc, Expansion::wotlk}; // all on one port
        std::optional<link::Fingerprint> map{}; // of one that may come to the login service
        std::uint16_t social = 0;               // where a social service is
        std::optional<link::Fingerprint> social_key{};
        std::shared_ptr<ChannelNames const> names{}; // of the channels of the game
        std::shared_ptr<AllZoneNames const> zones{};
    };

    Bench() : Bench(Wanted{}) {}
    explicit Bench(Wanted wanted) : m_wanted(std::move(wanted))
    {
        m_log.add_function({.level = cm::log::Level::debug, .call = [this](cm::log::Level, std::string_view line) {
                                std::lock_guard const lock{m_mutex};
                                m_lines += line;
                            }});
        for (auto* const key : {&m_centre, &m_login_key, &m_relay_key})
            *key = link::KeyPair::generate().value();
        auto const listener = link::test::pick_port();
        m_login_link = listener;
        m_store_link = link::test::pick_port();
        m_game = link::test::pick_port();
        auto db = login::db::open_database(m_dir / "login.db", "test", 0);
        BOOST_REQUIRE(db.has_value());
        auto stored = login::db::load_settings(db->db);
        BOOST_REQUIRE(stored.has_value());
        auto all = m_wanted.settings;
        all.try_emplace("login.address", "127.0.0.1");
        all.try_emplace("login.port", std::to_string(link::test::pick_port()));
        all.try_emplace("game.address", "127.0.0.1");
        for (auto const& [key, value] : all)
            BOOST_REQUIRE(stored->set(db->db, key, value, 0));
        start_proxy();
        start_store();
        start_login();
        BOOST_REQUIRE(eventually([this] { return ok("status").at("store").as_string() == "connected"; }));
        for (auto const version : m_wanted.realms)
            ok("realm.create", {{"name", "Realm " + std::string{link::to_string(version)}}, {"id", realm_of(version)},
                                   {"expansion", link::to_string(version)}, {"port", m_game}});
        start_relay();
        BOOST_REQUIRE(eventually([this] { return open_realms() == m_wanted.realms.size(); }));
    }
    ~Bench()
    {
        stop_relay();
        stop_login();
        stop_store();
        asio::post(m_proxy_io, [this] { m_proxy.reset(); m_proxy_io.stop(); });
        m_proxy_thread.join();
    }
    Bench(Bench const&) = delete;
    Bench& operator=(Bench const&) = delete;

    // --- The services ---

    void start_store()
    {
        vault::VaultServiceOptions options;
        options.data_dir = m_dir;
        options.database = m_dir / "store.db";
        options.log = &m_log;
        options.door = vault::DoorOptions{.listen = {asio::ip::address_v4::loopback(), m_store_link}, .key = m_centre, .login = m_login_key.fingerprint(), .relay = m_relay_key.fingerprint(), .social = m_wanted.social_key, .software = "test", .transport = link::Transport::network};
        BOOST_REQUIRE(eventually([&] {
            auto opened = vault::VaultService::open(options);
            if (opened)
                m_store = std::move(*opened);
            return m_store != nullptr;
        }));
        m_store_thread = std::thread{[this] { m_store->run(); }};
    }
    void stop_store()
    {
        if (!m_store)
            return;
        m_store->stop();
        m_store_thread.join();
        m_store.reset();
    }
    std::filesystem::path store_file() const { return m_dir / "store.db"; } // to read, or to write once it is stopped
    void start_login()
    {
        login::LoginServiceOptions options;
        options.data_dir = m_dir;
        options.database = m_dir / "login.db";
        options.log = &m_log;
        options.beat = 20ms; // the tests wait for what it sees
        options.store = login::StoreLinkOptions{.host = "127.0.0.1", .port = m_store_link, .key = m_login_key, .centre_key = m_centre.fingerprint(), .software = "test", .transport = link::Transport::network};
        options.relay = login::RelayDoorOptions{.listen = {asio::ip::address_v4::loopback(), m_login_link}, .key = m_centre, .relay = m_relay_key.fingerprint(), .map = m_wanted.map, .software = "test", .transport = link::Transport::network};
        std::string why;
        BOOST_REQUIRE_MESSAGE(eventually([&] {
            auto opened = login::LoginService::open(options);
            if (opened)
                m_login = std::move(*opened);
            else
                why = opened.error();
            return m_login != nullptr;
        }), why);
        m_login_thread = std::thread{[this] { m_login->run(); }};
    }
    void stop_login()
    {
        if (!m_login)
            return;
        m_login->stop();
        m_login_thread.join();
        m_login.reset();
    }
    void start_relay()
    {
        m_relay_io = std::make_unique<asio::io_context>(1);
        RelayOptions options{.login = {"127.0.0.1", m_login_link}, .store = {"127.0.0.1", m_proxy->port()}, .social = {"127.0.0.1", m_wanted.social}, .key = m_relay_key, .centre_key = m_centre.fingerprint(),
            .software = "test", .transport = link::Transport::network, .on_ports = {}, .times = m_wanted.times, .exempt_loopback = m_wanted.exempt_loopback};
        auto opened = Relay::open(*m_relay_io, m_log, std::move(options));
        BOOST_REQUIRE_MESSAGE(opened, (opened ? "" : opened.error()));
        m_relay = std::move(*opened);
        if (m_wanted.with_creation)
            m_relay->set_creation(small_creation(m_wanted.places));
        if (m_wanted.names)
            m_relay->set_channels(m_wanted.names);
        if (m_wanted.zones)
            m_relay->set_zones(m_wanted.zones);
        m_relay_thread = std::thread{[this] { m_relay_io->run(); }};
    }
    void stop_relay()
    {
        if (!m_relay)
            return;
        asio::post(*m_relay_io, [this] { m_relay->stop(); });
        m_relay_thread.join();
        m_relay.reset();
    }
    // As if it was killed: it says nothing to anyone.
    void kill_relay()
    {
        m_relay_io->stop();
        m_relay_thread.join();
        m_relay.reset();
        m_relay_io.reset();
    }
    // Between the relay and the store: what the store answers is held back, then lost with the link.
    void hold_answers(bool on) { in_proxy([this, on] { m_proxy->freeze(link::test::FaultProxy::Direction::to_client, on); }); }
    void hold_questions(bool on) { in_proxy([this, on] { m_proxy->freeze(link::test::FaultProxy::Direction::to_server, on); }); }
    void cut() { in_proxy([this] { m_proxy->cut_all(); }); }

    // --- What is asked of them ---

    cm::admin::Result command(cm::admin::Service service, std::string const& name, json::object args = {}) const
    {
        auto const answer = cm::admin::ask(m_dir, service, {1, name, std::move(args)}, 30s);
        if (!answer)
            return cm::unexpected(cm::admin::ApiError{"no_answer", answer.error()});
        return answer->reply.result;
    }
    json::value ok(std::string const& name, json::object args = {}) const
    {
        auto const service = name.starts_with("char.") ? cm::admin::Service::store : cm::admin::Service::login;
        auto result = command(service, name, std::move(args));
        BOOST_REQUIRE_MESSAGE(result, name << ": " << (result ? std::string{} : result.error().message));
        return std::move(*result);
    }
    json::object relay_status()
    {
        std::promise<json::object> promise;
        asio::post(*m_relay_io, [&] { promise.set_value(m_relay->status()); });
        return promise.get_future().get();
    }
    json::array realms() const { return ok("status").at("realms").as_array(); }
    std::size_t open_realms() const
    {
        return static_cast<std::size_t>(std::ranges::count_if(realms(), [](json::value const& one) { return one.at("online").as_bool(); }));
    }
    // The living characters of a realm, or the deleted ones.
    json::array characters(Expansion version, bool deleted = false) const
    {
        return ok("char.list", {{"realm", realm_of(version)}, {"deleted", deleted}}).at("characters").as_array();
    }
    std::int64_t sessions() const { return ok("status").at("sessions").as_int64(); }

    void account(std::string const& name, json::object more = {}) const
    {
        more["name"] = name;
        more["password"] = name;
        ok("account.create", std::move(more));
    }
    // Logged in; not at its realm yet.
    Player player(Expansion version, std::string const& name)
    {
        Player out{version, name, m_login->endpoint().port(), m_game};
        BOOST_REQUIRE_MESSAGE(out.logged_in(), out.login_said() << "; the log: " << log());
        return out;
    }
    // At its characters.
    Player at_screen(Expansion version, std::string const& name)
    {
        account(name);
        auto out = player(version, name);
        BOOST_REQUIRE((out.enter().code == ResponseCode::AUTH_OK));
        return out;
    }

    [[nodiscard]] std::uint16_t game_port() const noexcept { return m_game; }
    // For who else comes to them.
    [[nodiscard]] link::KeyPair const& centre_key() const noexcept { return m_centre; }
    [[nodiscard]] link::Fingerprint relay_key() const { return m_relay_key.fingerprint(); }
    [[nodiscard]] std::uint16_t login_link() const noexcept { return m_login_link; }
    [[nodiscard]] std::uint16_t store_link() const noexcept { return m_store_link; }
    [[nodiscard]] cm::log::Log& its_log() noexcept { return m_log; }
    [[nodiscard]] std::string log()
    {
        std::lock_guard const lock{m_mutex};
        return m_lines;
    }

private:
    void start_proxy()
    {
        m_proxy = std::make_unique<link::test::FaultProxy>(m_proxy_io, asio::ip::tcp::endpoint{asio::ip::address_v4::loopback(), m_store_link});
        m_proxy_thread = std::thread{[this] {
            auto const work = asio::make_work_guard(m_proxy_io);
            m_proxy_io.run();
        }};
    }
    template <class F>
    void in_proxy(F work)
    {
        std::promise<void> done;
        asio::post(m_proxy_io, [&] {
            work();
            done.set_value();
        });
        done.get_future().get();
    }

    Wanted m_wanted;
    cm::test::TempDir m_dir{"cm_relay"};
    std::mutex m_mutex;
    std::string m_lines;
    cm::log::Log m_log;
    link::KeyPair m_centre;
    link::KeyPair m_login_key;
    link::KeyPair m_relay_key;
    std::uint16_t m_login_link = 0;
    std::uint16_t m_store_link = 0;
    std::uint16_t m_game = 0;
    asio::io_context m_proxy_io{1};
    std::unique_ptr<link::test::FaultProxy> m_proxy;
    std::thread m_proxy_thread;
    std::unique_ptr<vault::VaultService> m_store;
    std::thread m_store_thread;
    std::unique_ptr<login::LoginService> m_login;
    std::thread m_login_thread;
    std::unique_ptr<asio::io_context> m_relay_io;
    std::unique_ptr<Relay> m_relay;
    std::thread m_relay_thread;
};

} // namespace cm::relay::test
