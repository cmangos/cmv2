// SPDX-License-Identifier: MIT
// The characters while they are played: the store service in this process, the login service and the maps over real links.
#define BOOST_TEST_MODULE cm_vault_play
#include <boost/test/included/unit_test.hpp>

#include <cm/test/Parts.h>

#include "Play.h"

#include "vault/db/Database.h"
#include "vault/server/VaultService.h"

#include <cm/admin/Client.h>
#include <cm/link/msg/StoreName.h>
#include <cm/link/test/FaultProxy.h>
#include <cm/log/Log.h>
#include <cm/store/Units.h>
#include <cm/store/Vfs.h>
#include <cm/test/TempDir.h>

#include <atomic>
#include <format>
#include <random>

using namespace cm;
using namespace cm::vault;
using namespace cm::vault::test;
using link::Expansion;
using link::PeerRole;
namespace json = boost::json;

namespace
{

constexpr std::uint64_t map_a = 2002;
constexpr std::uint64_t map_b = 2003;
constexpr std::uint64_t map_c = 2004; // of realm 2
constexpr std::uint64_t relay_id = 3001;

struct Server
{
    explicit Server(std::function<void(VaultServiceOptions&)> given = {}) : change(std::move(given))
    {
        log.add_function({.level = cm::log::Level::debug, .call = [this](cm::log::Level, std::string_view line) {
                              std::lock_guard const lock{mutex};
                              lines += line;
                          }});
        auto opened = open_database(dir / "store.db", "test", 1);
        BOOST_REQUIRE(opened.has_value());
        for (auto const& [realm, expansion] : {std::pair{1, Expansion::wotlk}, {2, Expansion::tbc}})
            BOOST_REQUIRE(put_realm(opened->db, {realm, expansion, {}}).value_or(false));
        start();
    }
    ~Server() { stop(); }
    Server(Server const&) = delete;
    Server& operator=(Server const&) = delete;

    void start()
    {
        VaultServiceOptions options;
        options.data_dir = dir.path();
        options.database = dir / "store.db";
        options.log = &log;
        options.door = DoorOptions{.listen = {boost::asio::ip::address_v4::loopback(), port}, .key = key, .login = login_key.fingerprint(),
            .relay = new_key().fingerprint()}; // not the one of the tests
        options.writer.retry_interval = 20ms;
        if (change)
            change(options);
        auto opened = VaultService::open(std::move(options));
        BOOST_REQUIRE_MESSAGE(opened, (opened ? std::string{} : opened.error()));
        service = std::move(*opened);
        port = service->door_port();
        thread = std::thread{[this] { service->run(); }};
    }
    void stop(std::optional<std::chrono::milliseconds> within = 0ms)
    {
        if (!service)
            return;
        service->stop(within);
        thread.join();
        service.reset();
    }
    [[nodiscard]] Address address() const { return {port, key.fingerprint(), link::Transport::automatic}; }

    // Before anybody plays: the game itself will make them. Its number.
    std::uint32_t make(std::string const& name, std::uint32_t account, std::int64_t realm = 1, std::optional<Point> back = {})
    {
        auto db = store::Database::open(dir / "store.db");
        BOOST_REQUIRE(db.has_value());
        Character wanted;
        wanted.realm = realm;
        wanted.account = account;
        wanted.name = name;
        wanted.money = 1000;
        wanted.place.at = {571, 1, 2, 3, 0};
        wanted.place.comes_back = back;
        auto const made = create_character(*db, wanted, {}, 1);
        BOOST_REQUIRE(made.has_value());
        return static_cast<std::uint32_t>(made->id);
    }
    // As the disk has it.
    Character disk(std::uint32_t character, std::int64_t realm = 1)
    {
        auto db = store::Database::open(dir / "store.db", {.create = false, .read_only = true});
        BOOST_REQUIRE(db.has_value());
        return find_character(*db, realm, character).value();
    }
    std::int64_t count(std::string const& table) const
    {
        auto db = store::Database::open(dir / "store.db", {.create = false, .read_only = true});
        BOOST_REQUIRE(db.has_value());
        return db->scalar_int64("SELECT count(*) FROM " + table).value().value_or(0);
    }
    json::value ok(std::string const& name, json::object args = {}) const
    {
        auto const answer = admin::ask(dir, admin::Service::store, {1, name, std::move(args)}, 20s);
        BOOST_REQUIRE_MESSAGE(answer, (answer ? std::string{} : answer.error()));
        BOOST_REQUIRE_MESSAGE(answer->reply.result, name);
        return *answer->reply.result;
    }
    std::string refused(std::string const& name, json::object args) const
    {
        auto const answer = admin::ask(dir, admin::Service::store, {1, name, std::move(args)}, 20s);
        BOOST_REQUIRE(answer.has_value());
        BOOST_REQUIRE_MESSAGE(!answer->reply.result, name << " should have been refused");
        return answer->reply.result.error().message;
    }

    cm::test::TempDir dir{"cm_vault_play"};
    std::mutex mutex;
    std::string lines;
    cm::log::Log log;
    link::KeyPair key = new_key();
    link::KeyPair login_key = new_key();
    std::uint16_t port = 0;
    std::function<void(VaultServiceOptions&)> change;
    std::unique_ptr<VaultService> service;
    std::thread thread;
};

// A server, the login service, a map A and a map B of realm 1.
struct Play
{
    explicit Play(std::function<void(VaultServiceOptions&)> change = {}) : server(std::move(change)) { know(); }

    void know()
    {
        login.know({Login::process(map_a, PeerRole::map, 1, a.peer.key), Login::process(map_b, PeerRole::map, 1, b.peer.key),
            Login::process(map_c, PeerRole::map, 2, key_c), Login::process(relay_id, PeerRole::relay, 1, key_relay)});
        BOOST_REQUIRE(a.peer.connected());
        BOOST_REQUIRE(b.peer.connected());
    }
    Epoch enter(std::uint32_t character, std::uint32_t account, World& map, std::uint64_t id)
    {
        auto const epoch = login.give(character, account, id);
        BOOST_REQUIRE(epoch.has_value());
        BOOST_REQUIRE((map.enter(character, *epoch) == msg::LoadResult::ok));
        return *epoch;
    }
    bool asked(World& map, std::size_t times)
    {
        return loop.until([&] { return map.asked_back.size() >= times; });
    }

    Server server;
    Loop loop;
    link::KeyPair key_c = new_key();
    link::KeyPair key_relay = new_key();
    Login login{loop, server.login_key, server.address()};
    World a{loop, new_key(), server.address()};
    World b{loop, new_key(), server.address()};
};

struct Faults // gone with the test, whatever happens
{
    Faults(store::vfs::Faults const& faults, std::filesystem::path const& where) { store::vfs::set_faults(faults, where); }
    ~Faults() { store::vfs::clear_faults(); }
    Faults(Faults const&) = delete;
    Faults& operator=(Faults const&) = delete;
};

// What stands between a map and the store, and fails when it is told to. It lives on the thread of the loop, to its end.
struct Proxy
{
    Proxy(Loop& given, std::uint16_t port)
        : loop(given), itself(loop.call([&] {
              return std::make_unique<link::test::FaultProxy>(
                  loop.io, boost::asio::ip::tcp::endpoint{boost::asio::ip::address_v4::loopback(), port});
          }))
    {
    }
    ~Proxy()
    {
        loop.call([this] { itself.reset(); });
    }
    Proxy(Proxy const&) = delete;
    Proxy& operator=(Proxy const&) = delete;

    Loop& loop;
    std::unique_ptr<link::test::FaultProxy> itself;
};

std::function<void(VaultServiceOptions&)> times(HolderTimes const& wanted)
{
    return [wanted](VaultServiceOptions& options) { options.holder_times = wanted; };
}

} // namespace

BOOST_AUTO_TEST_CASE(a_map_plays_a_character)
{
    Play p;
    auto const maria = p.server.make("Maria", 12);
    auto const bob = p.server.make("Bob", 13);
    BOOST_TEST((p.login.holder(maria).state == msg::LeaseState::free));
    BOOST_TEST(p.login.holder(maria).found);
    BOOST_TEST(!p.login.holder(99).found);
    BOOST_TEST(p.enter(maria, 12, p.a, map_a) == 1U);
    p.enter(bob, 13, p.a, map_a);
    BOOST_TEST(p.login.holder(maria).process == map_a);
    BOOST_TEST((p.login.holder(maria).state == msg::LeaseState::held));

    for (int i = 0; i < 5; ++i)
        p.a.play(maria);
    p.loop.call([&] { p.a.trade(maria, bob, 300); });
    p.a.play(bob);
    BOOST_REQUIRE(p.a.settled());
    BOOST_TEST(p.server.disk(maria).xp == 5);
    BOOST_TEST(p.server.disk(maria).money == 700);
    BOOST_TEST(p.server.disk(bob).money == 1300);
    BOOST_TEST(p.server.disk(bob).xp == 1);

    // What is asked of the console meanwhile.
    auto const shown = p.server.ok("char.show", {{"character", "Maria"}, {"realm", 1}});
    BOOST_TEST(shown.at("in_world").as_bool());
    BOOST_TEST(shown.at("map_process").as_int64() == static_cast<std::int64_t>(map_a));
    BOOST_TEST(shown.at("money").as_int64() == 700);
    BOOST_TEST(p.server.refused("char.delete", {{"character", "Maria"}, {"realm", 1}}).contains("in the world"));
    BOOST_TEST(p.server.refused("char.rename", {{"character", "Maria"}, {"name", "Marie"}, {"realm", 1}}).contains("in the world"));
    BOOST_TEST(p.server.refused("char.resume", {{"character", "Maria"}, {"realm", 1}}).contains("already"));
    p.server.ok("char.reserve", {{"name", "Zed"}, {"realm", 1}});
    auto const status = p.server.ok("status");
    BOOST_TEST(status.at("in_world").as_int64() == 2);
    BOOST_TEST(status.at("maps").as_int64() == 2);
    BOOST_TEST(status.at("saves").at("written").as_int64() >= 3);
    BOOST_TEST(status.at("saves").at("refused").as_int64() == 0);

    // It leaves: free, and as it was.
    p.a.leave(maria);
    BOOST_REQUIRE(p.a.settled());
    BOOST_TEST((p.login.holder(maria).state == msg::LeaseState::free));
    BOOST_TEST(!p.server.ok("char.show", {{"character", "Maria"}, {"realm", 1}}).at("in_world").as_bool());
    p.server.ok("char.rename", {{"character", "Maria"}, {"name", "Marie"}, {"realm", 1}});
    BOOST_TEST(p.enter(maria, 12, p.b, map_b) == 2U);
    BOOST_TEST((p.b.state(maria) == World::State{5, 700}));
    BOOST_TEST(p.loop.call([&] { return p.a.refused.size() + p.b.refused.size(); }) == 0U);
}

BOOST_AUTO_TEST_CASE(what_each_may_not_do)
{
    Play p;
    auto const maria = p.server.make("Maria", 12);
    auto const abroad = p.server.make("Ana", 12, 2);

    // Reserved for its account, on its realm.
    BOOST_TEST((p.login.reserve(99, 12, 1) == msg::ReserveResult::not_found));
    BOOST_TEST((p.login.reserve(maria, 13, 1) == msg::ReserveResult::not_owner));
    BOOST_TEST((p.login.reserve(maria, 12, 1, 2) == msg::ReserveResult::wrong_realm));
    BOOST_TEST((p.login.reserve(maria, 12, 1, 9) == msg::ReserveResult::unavailable)); // no such realm here, yet
    // Given to who reserved it, on a map of its realm.
    BOOST_TEST((p.login.grant(maria, 1, map_a).result == msg::GrantResult::not_reserved));
    BOOST_REQUIRE((p.login.reserve(maria, 12, 1) == msg::ReserveResult::reserved));
    BOOST_TEST((p.login.grant(maria, 2, map_a).result == msg::GrantResult::not_reserved));
    BOOST_TEST((p.login.grant(maria, 1, map_c).result == msg::GrantResult::wrong_realm));
    BOOST_TEST((p.login.grant(maria, 1, relay_id).result == msg::GrantResult::wrong_realm));
    BOOST_TEST((p.login.grant(maria, 1, 9999).result == msg::GrantResult::wrong_realm));
    BOOST_REQUIRE((p.login.reserve(maria, 12, 5) == msg::ReserveResult::reserved)); // a newer session
    BOOST_TEST((p.login.grant(maria, 1, map_a).result == msg::GrantResult::not_reserved));
    auto const granted = p.login.grant(maria, 5, map_a);
    BOOST_REQUIRE((granted.result == msg::GrantResult::granted));
    BOOST_TEST(p.login.grant(maria, 5, map_a).epoch == granted.epoch); // its answer was lost: the same
    BOOST_TEST((p.login.grant(maria, 5, map_b).result == msg::GrantResult::not_reserved));

    // Loaded and written by who holds it.
    BOOST_TEST((p.b.enter(maria, granted.epoch) == msg::LoadResult::not_holder));
    BOOST_TEST((p.a.enter(maria, granted.epoch - 1) == msg::LoadResult::stale_epoch));
    BOOST_TEST((p.a.enter(abroad, 0) == msg::LoadResult::wrong_realm));
    BOOST_REQUIRE((p.a.enter(maria, granted.epoch) == msg::LoadResult::ok));
    p.loop.call([&] { p.b.players[maria] = p.a.players[maria]; });
    p.b.play(maria);
    BOOST_REQUIRE(p.loop.until([&] { return !p.b.refused.empty(); }));
    BOOST_TEST((std::get<1>(p.b.refused.front()) == link::WriteRefusal::not_holder));
    BOOST_TEST(p.server.disk(maria).xp == 0);

    // A relay writes nothing, nor takes anything.
    Peer as_relay{p.loop, p.key_relay, PeerRole::relay, p.server.address(), [](auto const&) {}};
    as_relay.reconnector->start();
    BOOST_REQUIRE(as_relay.connected());
    BOOST_TEST((as_relay.ask(msg::LoadCharacter{maria, granted.epoch}).error().code == link::Errc::unknown_opcode));
    BOOST_TEST((as_relay.ask(msg::LeaseReserve{maria, 12, 1, 1, 9}).error().code == link::Errc::unknown_opcode));
    // The character screens are for the relay of the centre only.
    BOOST_TEST((as_relay.ask(msg::CharacterList{.session = 1, .realm = 1, .account = 7}).error().code == link::Errc::unknown_opcode));
    msg::CharacterWrite forged{maria, granted.epoch, 1, {}};
    as_relay.tell(forged);
    // Nor does a map take a character.
    BOOST_TEST((p.b.peer.ask(msg::LeaseGrant{maria, 1, 1, 5, map_b}).error().code == link::Errc::unknown_opcode));
    p.a.play(maria);
    BOOST_REQUIRE(p.a.settled());
    BOOST_TEST(p.server.disk(maria).xp == 1);

    // Nobody unknown comes in, and who is not known any more goes out.
    Peer stranger{p.loop, new_key(), PeerRole::map, p.server.address(), [](auto const&) {}};
    stranger.reconnector->start();
    p.login.know({Login::process(map_a, PeerRole::map, 1, p.a.peer.key)});
    BOOST_TEST(p.loop.until([&] { return p.b.peer.revoked && as_relay.revoked; }));
    BOOST_TEST(!stranger.connected(300ms));
    BOOST_TEST(!p.loop.call([&] { return p.a.peer.revoked; }));
}

// The name of somebody who is not in the world, or of another map: of the realm of the map only.
BOOST_AUTO_TEST_CASE(a_map_asks_who_somebody_is)
{
    Play p;
    auto const maria = p.server.make("Maria", 12);
    auto const bob = p.server.make("Bob", 13);
    auto const abroad = p.server.make("Ana", 12, 2);
    p.enter(bob, 13, p.b, map_b);
    auto const who = [&](std::vector<std::uint32_t> characters) {
        std::string out;
        auto const answer = p.a.peer.ask(msg::NameQuery{std::move(characters)}).value(); // GCC 14 would let go of it too early
        for (auto const& one : answer.names)
            out += one.state == msg::NameState::known ? one.name + " " : std::string{"? "};
        return out;
    };
    BOOST_TEST(who({maria, abroad, bob, 99}) == "Maria ? Bob ? ");
    Peer as_c{p.loop, p.key_c, PeerRole::map, p.server.address(), [](auto const&) {}};
    as_c.reconnector->start();
    BOOST_REQUIRE(as_c.connected());
    BOOST_TEST(as_c.ask(msg::NameQuery{{abroad}}).value().names.at(0).name == "Ana");
    BOOST_TEST((as_c.ask(msg::NameQuery{{maria}}).value().names.at(0).state == msg::NameState::unknown));
    // The new name, as soon as it was confirmed; and a deleted one is nobody.
    p.server.ok("char.rename", {{"character", "Maria"}, {"name", "Marie"}, {"realm", 1}});
    BOOST_TEST(who({maria}) == "Marie ");
    p.server.ok("char.delete", {{"character", "Marie"}, {"realm", 1}});
    BOOST_TEST(who({maria}) == "? ");
}

BOOST_AUTO_TEST_CASE(a_living_map_is_asked_for_it)
{
    Play p;
    auto const maria = p.server.make("Maria", 12);
    p.enter(maria, 12, p.a, map_a);
    p.a.play(maria);
    // Its player comes from elsewhere: the map sends its last write, then it is given.
    auto const epoch = p.enter(maria, 12, p.b, map_b);
    BOOST_TEST(epoch == 2U);
    BOOST_TEST((p.b.state(maria) == World::State{1, 1000}));
    BOOST_TEST(p.loop.call([&] { return p.a.asked_back.size(); }) == 1U);
    BOOST_TEST(p.loop.call([&] { return p.a.players.size(); }) == 0U);
    BOOST_TEST(p.loop.call([&] { return p.a.refused.size(); }) == 0U);
}

// A new name and an entry into the world, at the same time: the first one is done to its end before the other begins, however long the
// disk takes. Never a map that has a character under a name that is not its own any more.
BOOST_AUTO_TEST_CASE(a_name_and_an_entry_do_not_cross)
{
    Play p;
    auto const maria = p.server.make("Maria", 12);
    auto const rename = [&](std::string const& to) {
        return std::async(std::launch::async, [&p, to]() -> std::string {
            auto const answer = admin::ask(p.server.dir, admin::Service::store, {1, "char.rename", {{"character", "Maria"}, {"name", to}, {"realm", 1}}}, 20s);
            return !answer ? answer.error() : answer->reply.result ? std::string{} : answer->reply.result.error().message;
        });
    };
    BOOST_REQUIRE((p.login.reserve(maria, 12, 1) == msg::ReserveResult::reserved)); // its player is on the way
    {
        Faults const slow{{.sync_delay = 400ms}, p.server.dir.path()};
        // The name first. Nothing else is done with her until it is on the disk; both names are taken.
        auto first = rename("Marie");
        std::this_thread::sleep_for(100ms);
        auto second = rename("Mary");
        auto const begin = std::chrono::steady_clock::now();
        auto const granted = p.login.grant(maria, 1, map_a);
        BOOST_TEST((std::chrono::steady_clock::now() - begin > 200ms));
        BOOST_REQUIRE((granted.result == msg::GrantResult::granted));
        BOOST_TEST(first.get() == "");
        BOOST_TEST(second.get().contains("no such character")); // Marie, by then
        BOOST_REQUIRE((p.a.enter(maria, granted.epoch) == msg::LoadResult::ok));
        BOOST_TEST(p.server.disk(maria).name == "Marie");
        p.a.leave(maria);
        BOOST_REQUIRE(p.a.settled());

        // The entry first.
        BOOST_REQUIRE((p.login.reserve(maria, 12, 2) == msg::ReserveResult::reserved));
        auto entry = std::async(std::launch::async, [&] { return p.login.grant(maria, 2, map_a); });
        std::this_thread::sleep_for(100ms);
        BOOST_TEST(p.server.refused("char.rename", {{"character", std::to_string(maria)}, {"name", "Mary"}, {"realm", 1}}).contains("in the world"));
        BOOST_TEST(p.server.refused("char.delete", {{"character", std::to_string(maria)}, {"realm", 1}}).contains("in the world"));
        BOOST_TEST((entry.get().result == msg::GrantResult::granted));
        BOOST_TEST(p.server.disk(maria).name == "Marie");
    }
}

BOOST_AUTO_TEST_CASE(a_name_to_change_keeps_it_out)
{
    Play p;
    auto const maria = p.server.make("Maria", 12);
    BOOST_REQUIRE((p.login.reserve(maria, 12, 1) == msg::ReserveResult::reserved));
    BOOST_TEST(p.server.ok("char.ask_name", {{"character", "Maria"}, {"realm", 1}}).at("must_rename").as_bool());
    BOOST_TEST((p.login.grant(maria, 1, map_a).result == msg::GrantResult::not_reserved)); // asked since it was reserved
    BOOST_TEST((p.login.reserve(maria, 12, 2) == msg::ReserveResult::must_rename));
    BOOST_TEST(p.server.ok("char.show", {{"character", "Maria"}, {"realm", 1}}).at("must_rename").as_bool());
    p.server.stop(); // it is still so afterwards
    p.server.start();
    BOOST_REQUIRE(p.login.peer.connected());
    BOOST_TEST(!p.login.give(maria, 12, map_a).has_value());
    p.server.ok("char.rename", {{"character", "Maria"}, {"name", "Marie"}, {"realm", 1}});
    BOOST_TEST(p.login.give(maria, 12, map_a).has_value());
}

// It says that it heard, and nothing comes: asked again. Then it does not have it any more: free.
BOOST_AUTO_TEST_CASE(a_map_that_forgets_is_asked_again)
{
    Play p{times({.ask_again = 100ms})};
    auto const maria = p.server.make("Maria", 12);
    auto const mona = p.server.make("Mona", 12);
    p.enter(maria, 12, p.a, map_a);
    p.loop.call([&] { p.a.obeys = false; });
    BOOST_TEST((p.login.reserve(maria, 12, 1) == msg::ReserveResult::busy));
    BOOST_REQUIRE(p.asked(p.a, 1));
    BOOST_TEST((p.login.reserve(maria, 12, 1) == msg::ReserveResult::busy)); // not asked twice at once
    BOOST_TEST((p.login.holder(maria).state == msg::LeaseState::recalling));
    std::this_thread::sleep_for(150ms);
    BOOST_TEST(p.loop.call([&] { return p.a.asked_back.size(); }) == 1U);
    p.loop.call([&] { p.a.players.clear(); });
    BOOST_TEST((p.login.reserve(maria, 12, 1) == msg::ReserveResult::busy));
    BOOST_REQUIRE(p.asked(p.a, 2));
    BOOST_TEST(p.login.give(mona, 12, map_a).has_value());
}

BOOST_AUTO_TEST_CASE(an_account_has_one_character_in_the_world)
{
    Play p{times({.other_leaves = 200ms})};
    auto const ana = p.server.make("Ana", 12);
    auto const bea = p.server.make("Bea", 12);
    auto const abroad = p.server.make("Cid", 12, 2);
    auto const other = p.server.make("Dan", 13);
    BOOST_REQUIRE((p.login.reserve(bea, 12, 78) == msg::ReserveResult::reserved)); // neither is in the world: the first given wins
    p.enter(ana, 12, p.a, map_a);
    BOOST_TEST((p.login.grant(bea, 78, map_b).result == msg::GrantResult::busy));
    BOOST_TEST((p.login.reserve(bea, 12, 78) == msg::ReserveResult::busy));
    BOOST_TEST((p.login.reserve(abroad, 12, 78, 2) == msg::ReserveResult::busy));
    BOOST_TEST(p.loop.call([&] { return p.a.asked_back.size(); }) == 0U); // it leaves by itself, usually
    p.enter(other, 13, p.b, map_b);
    std::this_thread::sleep_for(250ms);
    BOOST_TEST((p.login.reserve(bea, 12, 78) == msg::ReserveResult::busy));
    BOOST_REQUIRE(p.asked(p.a, 1));
    BOOST_TEST(p.enter(bea, 12, p.b, map_b) == 1U);
}

BOOST_AUTO_TEST_CASE(the_characters_of_a_map_that_fell_are_free_at_once)
{
    Play p;
    auto const maria = p.server.make("Maria", 12, 1, Point{530, 9, 8, 7, 6});
    auto const bob = p.server.make("Bob", 13);
    p.enter(maria, 12, p.a, map_a);
    p.enter(bob, 13, p.a, map_a);
    p.a.play(maria);
    BOOST_REQUIRE(p.a.settled());
    BOOST_REQUIRE(p.login.dead(map_a));
    BOOST_TEST(p.server.disk(maria).held_by == 0U);
    BOOST_TEST(p.server.disk(maria).place.at.map == 530); // its instance fell: at the entrance
    BOOST_TEST(p.server.disk(maria).xp == 1);
    BOOST_TEST(p.server.disk(bob).place.at.map == 571);
    BOOST_TEST(p.login.dead(map_a)); // said again
    // Nothing is given to it any more; what it still writes is refused.
    BOOST_REQUIRE((p.login.reserve(bob, 13, 1) == msg::ReserveResult::reserved));
    BOOST_TEST((p.login.grant(bob, 1, map_a).result == msg::GrantResult::unavailable));
    BOOST_TEST((p.login.grant(bob, 1, map_b).result == msg::GrantResult::granted));
    p.a.play(maria);
    p.a.play(bob);
    BOOST_REQUIRE(p.loop.until([&] { return p.a.refused.size() == 2; }));
    BOOST_TEST((std::get<1>(p.a.refused[0]) == link::WriteRefusal::not_holder));
    BOOST_TEST((std::get<1>(p.a.refused[1]) == link::WriteRefusal::stale_epoch));
    BOOST_TEST(p.server.disk(maria).xp == 1);
}

// The login service says it again while the disk is still writing: it is told that it is done once it is.
BOOST_AUTO_TEST_CASE(a_fall_is_confirmed_once_it_is_on_the_disk)
{
    Play p;
    auto const maria = p.server.make("Maria", 12);
    p.enter(maria, 12, p.a, map_a);
    Faults const slow{{.sync_delay = 700ms}, p.server.dir.path()};
    BOOST_REQUIRE(p.login.dead(map_a)); // again every 200 ms
    BOOST_TEST(p.server.disk(maria).held_by == 0U);
}

// Cut from the store, it is left alone for a while. Then its characters go to who asks, and to nobody else.
BOOST_AUTO_TEST_CASE(a_silent_map_loses_what_somebody_wants)
{
    Play p{times({.silence = 400ms})};
    auto const maria = p.server.make("Maria", 12);
    auto const bob = p.server.make("Bob", 13);
    Proxy const proxy{p.loop, p.server.port};
    auto const key = new_key();
    constexpr std::uint64_t map_d = 2010;
    World d{p.loop, key, {proxy.itself->port(), p.server.key.fingerprint(), link::Transport::network}};
    p.login.know({Login::process(map_a, PeerRole::map, 1, p.a.peer.key), Login::process(map_b, PeerRole::map, 1, p.b.peer.key),
        Login::process(map_d, PeerRole::map, 1, key)});
    BOOST_REQUIRE(d.peer.connected());
    p.enter(maria, 12, d, map_d);
    p.enter(bob, 13, d, map_d);
    d.play(maria);
    BOOST_REQUIRE(d.settled());

    p.loop.call([&] { proxy.itself->freeze(link::test::FaultProxy::Direction::to_server, true); proxy.itself->cut_all(); });
    d.play(maria);
    BOOST_TEST((p.login.reserve(maria, 12, 1) == msg::ReserveResult::busy));
    auto const epoch = p.enter(maria, 12, p.b, map_b);
    BOOST_TEST((p.b.state(maria) == World::State{1, 1000}));
    p.b.play(maria);
    BOOST_REQUIRE(p.b.settled());

    // It comes back: it is told to drop her, it keeps the other.
    p.loop.call([&] { proxy.itself->freeze(link::test::FaultProxy::Direction::to_server, false); });
    BOOST_REQUIRE(p.loop.until([&] { return d.dropped == 1; }));
    BOOST_TEST(!d.state(maria).has_value());
    d.play(bob);
    BOOST_REQUIRE(d.settled());
    BOOST_TEST(p.server.disk(bob).xp == 1);
    BOOST_TEST(p.server.disk(maria).xp == 2);
    BOOST_TEST(p.login.holder(maria).epoch == epoch);
}

BOOST_AUTO_TEST_CASE(what_is_not_used_is_given_up)
{
    Play p{times({.reservation = 2s, .never_loaded = 2s})};
    auto const maria = p.server.make("Maria", 12);
    auto said = msg::ReserveResult::unavailable; // as long as the disk is too slow to answer: asked again
    for (int i = 0; i < 10 && said == msg::ReserveResult::unavailable; ++i)
        said = p.login.reserve(maria, 12, 1);
    BOOST_REQUIRE((said == msg::ReserveResult::reserved));
    BOOST_TEST((p.login.holder(maria).state == msg::LeaseState::reserved));
    std::this_thread::sleep_for(2100ms);
    BOOST_TEST((p.login.grant(maria, 1, map_a).result == msg::GrantResult::not_reserved));
    // Given, and its map does nothing with it.
    auto const epoch = p.login.give(maria, 12, map_a);
    BOOST_REQUIRE(epoch.has_value());
    BOOST_TEST(p.loop.until([&] { return true; }));
    for (int i = 0; i < 400 && p.login.holder(maria).state != msg::LeaseState::free; ++i)
        std::this_thread::sleep_for(50ms);
    BOOST_TEST((p.login.holder(maria).state == msg::LeaseState::free));
    BOOST_TEST((p.a.enter(maria, *epoch) == msg::LoadResult::not_holder));
    // One that is played stays.
    p.enter(maria, 12, p.a, map_a);
    std::this_thread::sleep_for(3s);
    BOOST_TEST((p.login.holder(maria).state == msg::LeaseState::held));
}

BOOST_AUTO_TEST_CASE(what_a_character_cannot_hold_sets_it_aside)
{
    Play p;
    auto const maria = p.server.make("Maria", 12);
    auto const bob = p.server.make("Bob", 13);
    auto const epoch = p.enter(maria, 12, p.a, map_a);
    p.a.play(maria);
    BOOST_REQUIRE(p.a.settled());
    p.loop.call([&] {
        msg::CharacterWrite wrong{maria, epoch, 2, {}};
        wrong.difference.changes.character_quest_done.put = {{.quest_id = 133}};
        (void)p.a.outbox->write<msg::CharacterWrite>(maria, epoch, [&](Seq seq) { wrong.seq = seq; return wrong; });
    });
    BOOST_REQUIRE(p.loop.until([&] { return !p.a.refused.empty(); }));
    BOOST_TEST((std::get<1>(p.a.refused.front()) == link::WriteRefusal::invalid));
    BOOST_TEST(std::get<2>(p.a.refused.front()).contains("character_quest_done"));
    BOOST_TEST((p.login.reserve(maria, 12, 1) == msg::ReserveResult::quarantined));
    auto const says = [](json::value const& answer, std::string const& what) { return std::string{answer.at(what).as_string()}; };
    BOOST_TEST(says(p.server.ok("char.show", {{"character", "Maria"}, {"realm", 1}}), "set_aside").contains("character_quest_done"));
    BOOST_TEST(says(p.server.ok("char.resume", {{"character", "Maria"}, {"realm", 1}}), "was_set_aside").contains("character_quest_done"));
    p.enter(maria, 12, p.b, map_b);
    BOOST_TEST((p.b.state(maria) == World::State{1, 1000}));

    // Or its map cannot play what it loaded.
    auto const his = p.enter(bob, 13, p.a, map_a);
    msg::CharacterRefused refused{7, bob, his + 1, msg::RefusalReason::content, 0, "spell 99 is not known"};
    BOOST_TEST((p.a.peer.ask(refused)->result == msg::QuarantineResult::not_holder));
    refused.epoch = his;
    BOOST_TEST((p.a.peer.ask(refused)->result == msg::QuarantineResult::quarantined));
    BOOST_TEST((p.a.peer.ask(refused)->result == msg::QuarantineResult::quarantined)); // its answer was lost
    BOOST_TEST((p.login.reserve(bob, 13, 2) == msg::ReserveResult::quarantined));
    BOOST_TEST(p.server.disk(bob).set_aside.value_or("").contains("spell 99"));
}

// The disk refuses everything: nothing is confirmed, nothing is lost, and all of it is there once it writes again.
BOOST_AUTO_TEST_CASE(a_disk_that_refuses_for_a_while)
{
    Play p;
    auto const maria = p.server.make("Maria", 12);
    auto const bob = p.server.make("Bob", 13);
    p.enter(maria, 12, p.a, map_a);
    p.enter(bob, 13, p.a, map_a);
    {
        Faults const refuses{{.fail_write = true}, p.server.dir.path()};
        for (int i = 0; i < 20; ++i)
            p.a.play(maria);
        p.loop.call([&] { p.a.trade(maria, bob, 10); });
        p.a.leave(bob);
        std::this_thread::sleep_for(300ms);
        p.a.play(maria); // it is known to refuse by now
        std::this_thread::sleep_for(100ms);
        BOOST_TEST(!p.loop.call([&] { return p.a.outbox->empty(); }));
        BOOST_TEST(p.loop.call([&] { return p.a.outbox->stats().acked; }) == 0U);
        BOOST_TEST((p.login.reserve(maria, 12, 1) == msg::ReserveResult::unavailable));
    }
    BOOST_REQUIRE(p.a.settled());
    BOOST_TEST(p.server.disk(maria).xp == 21);
    BOOST_TEST(p.server.disk(maria).money == 990);
    BOOST_TEST(p.server.disk(bob).money == 1010);
    BOOST_TEST(p.server.disk(bob).held_by == 0U);
    BOOST_TEST(p.loop.call([&] { return p.a.refused.size() + p.a.eras; }) == 0U);
    BOOST_TEST(p.loop.call([&] { return p.a.outbox->stats().resent; }) == 0U); // the store had them: they waited there
}

BOOST_AUTO_TEST_CASE(a_disk_that_refuses_for_too_long_is_a_fall)
{
    std::atomic<int> falls{0};
    Play p{[&](VaultServiceOptions& options) { options.on_fall = [&](std::string const&) { ++falls; }; }};
    auto const maria = p.server.make("Maria", 12);
    p.enter(maria, 12, p.a, map_a);
    p.server.ok("setting.set", {{"key", "store.degraded_fall_s"}, {"value", "1"}});
    std::this_thread::sleep_for(1500ms);
    BOOST_TEST(falls == 0); // it writes
    {
        Faults const refuses{{.fail_write = true}, p.server.dir.path()};
        p.a.play(maria);
        std::this_thread::sleep_for(500ms);
        BOOST_TEST(falls == 0);
        for (int i = 0; i < 100 && falls == 0; ++i)
            std::this_thread::sleep_for(50ms);
        std::this_thread::sleep_for(1200ms);
        BOOST_TEST(falls == 1); // said once
    }
}

// It is read as its last write leaves it, even when that one is not on the disk yet; and not for a map that lost it meanwhile.
BOOST_AUTO_TEST_CASE(a_character_is_read_after_its_last_write)
{
    Play p;
    auto const maria = p.server.make("Maria", 12);
    auto const epoch = p.enter(maria, 12, p.a, map_a);
    Faults const slow{{.sync_delay = 600ms}, p.server.dir.path()};
    p.a.play(maria);
    std::this_thread::sleep_for(50ms);
    auto const begin = std::chrono::steady_clock::now();
    auto const image = p.a.peer.ask(msg::LoadCharacter{maria, epoch}, 20s);
    BOOST_REQUIRE(image.has_value());
    BOOST_REQUIRE((image->result == msg::LoadResult::ok));
    BOOST_TEST(image->image.rows.character_progress->xp == 1);
    BOOST_TEST(image->image.next_seq == 2U);
    BOOST_TEST((std::chrono::steady_clock::now() - begin > 100ms));

    p.a.play(maria);
    std::this_thread::sleep_for(50ms);
    auto gone = std::async(std::launch::async, [&] { return p.a.peer.ask(msg::LoadCharacter{maria, epoch}, 20s); });
    std::this_thread::sleep_for(50ms);
    BOOST_TEST(p.login.dead(map_a));
    auto const late = gone.get();
    BOOST_REQUIRE(late.has_value());
    BOOST_TEST((late->result == msg::LoadResult::not_holder || late->result == msg::LoadResult::ok)); // before, or after
    BOOST_TEST((p.a.peer.ask(msg::LoadCharacter{maria, epoch}, 20s)->result == msg::LoadResult::not_holder));
}

// The queue at its bound: what it cannot take is not answered, and comes again.
BOOST_AUTO_TEST_CASE(more_than_the_queue_can_take)
{
    Play p{[](VaultServiceOptions& options) { options.writer.max_queued_jobs = 4; }};
    std::vector<std::uint32_t> all;
    World d{p.loop, new_key(), p.server.address(), {}, {.resend_after = 100ms, .resend_most = 300ms}};
    p.login.know({Login::process(map_a, PeerRole::map, 1, p.a.peer.key), Login::process(map_b, PeerRole::map, 1, p.b.peer.key),
        Login::process(2010, PeerRole::map, 1, d.peer.key)});
    BOOST_REQUIRE(d.peer.connected());
    for (std::uint32_t i = 0; i < 20; ++i)
    {
        all.push_back(p.server.make(std::string{"Actor"} + static_cast<char>('a' + i), 100 + i));
        p.enter(all.back(), 100 + i, d, 2010);
    }
    {
        Faults const slow{{.sync_delay = 200ms}, p.server.dir.path()};
        for (auto const one : all)
            d.play(one);
        for (auto const one : all)
            d.leave(one); // nothing follows: only the outbox sends them again
        BOOST_REQUIRE(d.settled(30s));
    }
    for (auto const one : all)
    {
        BOOST_TEST(p.server.disk(one).xp == 1);
        BOOST_TEST(p.server.disk(one).held_by == 0U);
    }
    BOOST_TEST(p.loop.call([&] { return d.outbox->stats().resent; }) > 0U);
    BOOST_TEST(p.loop.call([&] { return d.refused.size(); }) == 0U);
}

// The link cut again and again while they play: each change once, whatever was heard.
BOOST_AUTO_TEST_CASE(a_link_that_keeps_falling)
{
    Play p;
    Proxy const proxy{p.loop, p.server.port};
    World d{p.loop, new_key(), {proxy.itself->port(), p.server.key.fingerprint(), link::Transport::network}};
    p.login.know({Login::process(map_a, PeerRole::map, 1, p.a.peer.key), Login::process(map_b, PeerRole::map, 1, p.b.peer.key),
        Login::process(2010, PeerRole::map, 1, d.peer.key)});
    BOOST_REQUIRE(d.peer.connected());
    std::vector<std::uint32_t> all;
    for (std::uint32_t i = 0; i < 6; ++i)
    {
        all.push_back(p.server.make(std::string{"Actor"} + static_cast<char>('a' + i), 100 + i));
        p.enter(all.back(), 100 + i, d, 2010);
    }
    std::mt19937 random{20261228};
    std::map<std::uint32_t, std::int64_t> played;
    auto const caught_up = [&] { return p.loop.call([&] { return d.caught_up; }); };
    // Until one falls with writes on their way: some had arrived, their answer lost.
    for (int cut = 0; cut < 25 || (cut < 500 && caught_up() == 0U); ++cut)
    {
        BOOST_REQUIRE(d.peer.connected()); // else nothing falls
        for (int i = 0; i < 40; ++i)
        {
            auto const one = all[random() % all.size()];
            auto const other = all[random() % all.size()];
            p.loop.call([&] {
                d.change(one);
                ++played[one];
                if (i % 4 == 0)
                    d.trade(one, other, 1 + i);
            });
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{random() % 15});
        p.loop.call([&] { proxy.itself->cut_all(); });
    }
    BOOST_REQUIRE(d.settled());
    std::int64_t money = 0;
    for (auto const one : all)
    {
        auto const disk = p.server.disk(one);
        BOOST_TEST(disk.xp == played[one]);
        BOOST_TEST((World::State{disk.xp, disk.money} == *d.state(one)));
        money += disk.money;
    }
    BOOST_TEST(money == 6000);
    BOOST_TEST(p.loop.call([&] { return d.refused.size() + d.dropped + d.eras; }) == 0U);
    BOOST_TEST(caught_up() > 0U);
}

// A trade is on the disk, its answer lost with the link, and one of the two is elsewhere when the map comes back: it is told to drop
// him, and must not undo the trade for her.
BOOST_AUTO_TEST_CASE(a_trade_whose_answer_was_lost)
{
    Play p;
    Proxy const proxy{p.loop, p.server.port};
    World d{p.loop, new_key(), {proxy.itself->port(), p.server.key.fingerprint(), link::Transport::network}};
    p.login.know({Login::process(map_a, PeerRole::map, 1, p.a.peer.key), Login::process(map_b, PeerRole::map, 1, p.b.peer.key),
        Login::process(2010, PeerRole::map, 1, d.peer.key)});
    BOOST_REQUIRE(d.peer.connected());
    auto const maria = p.server.make("Maria", 12);
    auto const bob = p.server.make("Bob", 13);
    p.enter(maria, 12, d, 2010);
    p.enter(bob, 13, d, 2010);
    p.loop.call([&] {
        proxy.itself->freeze(link::test::FaultProxy::Direction::to_client, true);
        d.trade(maria, bob, 300);
        d.last_write(bob);
    });
    for (int i = 0; i < 500 && p.server.disk(bob).held_by != 0; ++i)
        std::this_thread::sleep_for(10ms);
    p.enter(bob, 13, p.b, map_b);
    p.loop.call([&] {
        proxy.itself->freeze(link::test::FaultProxy::Direction::to_client, false);
        proxy.itself->cut_all();
    });
    d.play(maria);
    BOOST_REQUIRE(p.loop.until([&] { return d.outbox->empty() && !d.players.contains(bob); }));
    BOOST_REQUIRE(d.settled());
    BOOST_TEST((d.state(maria) == World::State{1, 700}));
    BOOST_TEST(p.server.disk(maria).money + p.server.disk(bob).money == 2000);
}

// The numbers of the items that a map will make: its own, the same ones when it asks again, still its own after the store started
// again, and nobody's once it is gone.
BOOST_AUTO_TEST_CASE(numbers_for_the_items_of_a_map)
{
    Play p;
    auto const maria = p.server.make("Maria", 12);
    msg::IdReserve const wanted{7, msg::ReserveKind::item, 10};
    auto const given = p.a.peer.ask(wanted).value();
    BOOST_REQUIRE((given == msg::IdRange{msg::IdResult::ok, 1, 10}));
    BOOST_TEST((p.a.peer.ask(wanted).value() == given));
    BOOST_TEST((p.b.peer.ask(wanted).value() == msg::IdRange{msg::IdResult::ok, 11, 20})); // the same key, of another
    BOOST_TEST((p.a.peer.ask(msg::IdReserve{8, msg::ReserveKind::item, 10}).value().first == 21U));
    {
        Faults const refuses{{.fail_write = true}, p.server.dir.path()};
        auto const not_now = p.a.peer.ask(msg::IdReserve{9, msg::ReserveKind::item, 10}, 500ms);
        BOOST_REQUIRE(!not_now);
        BOOST_TEST(link::is_temporary(not_now.error().code));
    }
    p.server.stop();
    p.server.start();
    BOOST_REQUIRE(p.loop.until([&] { return p.a.eras == 1; }));
    p.enter(maria, 12, p.a, map_a);
    p.loop.call([&] {
        p.a.numbers = {5};
        p.a.rummage(maria, 0);
    });
    BOOST_REQUIRE(p.a.settled());
    BOOST_TEST(p.server.count("item") == 1);
    BOOST_TEST(p.server.count("id_reserve") >= 3);
    BOOST_REQUIRE(p.login.dead(map_a));
    for (int i = 0; i < 2000 && p.server.count("id_reserve") != 1; ++i)
        std::this_thread::sleep_for(10ms);
    BOOST_TEST(p.server.count("id_reserve") == 1); // those of the other map
}

// --- The mail ---

namespace
{

// Maria is on the map A, with a sword; Bob on the map B.
struct Post : Play
{
    explicit Post(std::function<void(VaultServiceOptions&)> change = {}) : Play(std::move(change))
    {
        enter(maria, 12, a, map_a);
        enter(bob, 13, b, map_b);
        loop.call([&] { a.rummage(maria, 0); }); // asks for numbers
        BOOST_REQUIRE(loop.until([&] { return !a.numbers.empty(); }));
        loop.call([&] { a.rummage(maria, 0); });
        BOOST_REQUIRE(a.settled());
        sword = a.players.at(maria).rows.item.at(0).item_id;
    }
    std::int64_t money() const
    {
        auto db = store::Database::open(server.dir / "store.db", {.create = false, .read_only = true});
        std::int64_t sum = 0;
        for (auto const* const sql : {"SELECT money FROM character_progress", "SELECT money FROM mail", "SELECT deposit + current_bid FROM auction"})
            BOOST_REQUIRE(store::each_row(db->query(sql), [&](store::Statement const& row) { sum += row.int64(0); }).has_value());
        return sum;
    }
    // What he was shown when he opened it.
    std::vector<msg::MailEntry> mailbox(World& map, std::uint32_t character, std::size_t letters)
    {
        BOOST_REQUIRE(loop.until([&] {
            map.open_mailbox(character);
            return map.players.at(character).mailbox.size() == letters;
        }));
        return loop.call([&] { return map.players.at(character).mailbox; });
    }

    // Nothing comes back from the store any more by there.
    void mute(Proxy const& proxy)
    {
        loop.call([&] { proxy.itself->freeze(link::test::FaultProxy::Direction::to_client, true); });
    }

    std::uint32_t maria = server.make("Maria", 12);
    std::uint32_t bob = server.make("Bob", 13);
    std::int64_t sword = 0;
};

msg::AuctionView one_offer_later(msg::AuctionView lot)
{
    ++lot.version;
    return lot;
}

} // namespace

BOOST_FIXTURE_TEST_CASE(a_letter_from_one_map_to_another, Post)
{
    loop.call([&] { a.post(maria, "bob", 300, sword, 200); });
    BOOST_REQUIRE(loop.until([&] { return b.notices.size() == 1; }));
    BOOST_REQUIRE(a.settled());
    BOOST_TEST((b.notices[0].kind == msg::NoticeKind::new_mail));
    BOOST_TEST(b.notices[0].character == bob);
    BOOST_TEST(b.notices[0].from == maria);
    BOOST_TEST((a.state(maria) == World::State{1, 700}));
    BOOST_TEST(server.disk(maria).money == 700);

    auto const letter = mailbox(b, bob, 1).at(0);
    BOOST_TEST(letter.mail == b.notices[0].record);
    BOOST_TEST(b.peer.ask(msg::ItemText{letter.text}).value().text == "A letter.");
    BOOST_TEST(!b.peer.ask(msg::ItemText{letter.text + 1}).value().found);
    BOOST_TEST((a.peer.ask(msg::MailList{bob, 1, 50}).value().result == msg::MailListResult::not_holder));
    loop.call([&] { b.take_item(bob, letter, letter.items.item.at(0)); });
    BOOST_REQUIRE(b.settled());
    BOOST_TEST(b.state(bob)->money == 800);
    BOOST_TEST(b.state(bob)->items.starts_with(std::to_string(sword)));
    BOOST_REQUIRE(loop.until([&] { return a.notices.size() == 1; })); // she is paid
    BOOST_TEST(mailbox(a, maria, 1).at(0).money == 200U);
    BOOST_TEST(money() == 2000);

    // What he does next goes on from there.
    b.play(bob);
    b.leave(bob);
    BOOST_REQUIRE(b.settled());
    BOOST_TEST(server.disk(bob).money == 800);
    BOOST_TEST(server.disk(bob).held_by == 0U);
}

// Sold on one map, bid on from two, over by itself: each is told what concerns him, wherever he is.
BOOST_AUTO_TEST_CASE(an_auction_between_maps)
{
    Post p{[](VaultServiceOptions& options) { options.old_mail_every = 20ms; }};
    auto const carl = p.server.make("Carl", 14);
    p.enter(carl, 14, p.b, map_b);
    auto const thing = [&] { return std::ranges::find(p.a.players.at(p.maria).rows.item, p.sword, &gen::ItemRow::item_id); };
    p.loop.call([&] { p.a.sell(p.maria, *thing(), 100, 500, 3600, 40, 100); });
    BOOST_REQUIRE(p.a.settled());
    BOOST_TEST(p.a.state(p.maria)->money == 960);
    auto const shown = [&] { return p.a.peer.ask(msg::AuctionListOwner{p.maria, 1}).value().auctions; };
    BOOST_REQUIRE(shown().size() == 1U);
    auto const lot = shown().at(0);
    BOOST_TEST(lot.item.item.at(0).item_id == p.sword);
    BOOST_TEST((p.b.peer.ask(msg::AuctionListOwner{p.maria, 1})->result == msg::AuctionListResult::not_holder));

    p.loop.call([&] { p.b.offer(p.bob, lot, 150); });
    BOOST_REQUIRE(p.b.settled());
    p.loop.call([&] { p.b.offer(carl, lot, 200); }); // he sees it as it was
    BOOST_REQUIRE(p.b.settled());
    BOOST_TEST(p.b.state(carl)->money == 1000);
    BOOST_TEST(p.loop.call([&] { return p.b.answers[msg::EconomyResult::version_conflict]; }) == 1U);
    p.loop.call([&] { p.b.offer(carl, one_offer_later(lot), 200); });
    BOOST_REQUIRE(p.b.settled());
    BOOST_TEST(p.b.peer.ask(msg::AuctionListBidder{carl, 1})->auctions.at(0).bid == 200U);
    BOOST_REQUIRE(p.loop.until([&] { return p.b.notices.size() >= 2; }));
    BOOST_TEST((p.b.notices[0].kind == msg::NoticeKind::auction_outbid));
    BOOST_TEST(p.b.notices[0].character == p.bob);
    BOOST_TEST(p.b.notices[0].record == lot.auction);
    BOOST_TEST(p.b.notices[0].amount == 200U);
    BOOST_TEST(p.b.notices[0].entry == lot.item.item.at(0).entry);
    BOOST_TEST((p.b.notices[1].kind == msg::NoticeKind::new_mail));
    BOOST_TEST(p.money() == 3000);

    // Its time comes: the sword to Carl, the money to Maria, less the cut.
    BOOST_REQUIRE(store::Database::open(p.server.dir / "store.db", {.create = false})->exec("UPDATE auction SET expire_at = 1").has_value());
    BOOST_REQUIRE(p.loop.until([&] { return p.a.notices.size() >= 2 && p.b.notices.size() >= 4; }));
    BOOST_TEST((p.a.notices[0].kind == msg::NoticeKind::auction_sold));
    BOOST_TEST(p.a.notices[0].from == carl);
    BOOST_TEST((p.b.notices[2].kind == msg::NoticeKind::auction_won));
    BOOST_TEST(shown().empty());
    BOOST_TEST(p.server.count("auction") == 0);
    BOOST_TEST(p.mailbox(p.a, p.maria, 1).at(0).money == 200U + 40 - 20);
    BOOST_TEST(p.money() == 3000 - 20);
    auto const won = p.mailbox(p.b, carl, 1).at(0);
    p.loop.call([&] { p.b.take_item(carl, won, won.items.item.at(0)); });
    BOOST_REQUIRE(p.b.settled());
    BOOST_TEST(p.b.state(carl)->items.starts_with(std::to_string(p.sword)));
    BOOST_TEST(p.server.count("item") == 1);
}

// The answer is lost with the link, several times: the same one comes in the end, and it is done once.
BOOST_FIXTURE_TEST_CASE(a_letter_whose_answer_was_lost, Post)
{
    Proxy const proxy{loop, server.port};
    World d{loop, new_key(), {proxy.itself->port(), server.key.fingerprint(), link::Transport::network}};
    login.know({Login::process(map_a, PeerRole::map, 1, a.peer.key), Login::process(map_b, PeerRole::map, 1, b.peer.key),
        Login::process(2010, PeerRole::map, 1, d.peer.key)});
    BOOST_REQUIRE(d.peer.connected());
    auto const carl = server.make("Carl", 14);
    enter(carl, 14, d, 2010);
    mute(proxy);
    loop.call([&] { d.post(carl, "Bob", 300); });
    BOOST_REQUIRE(loop.until([&] { return b.notices.size() == 1; }));
    BOOST_TEST(loop.call([&] { return d.players.at(carl).acts; }));
    loop.call([&] {
        d.change(carl); // nothing of it changes before the answer
        d.last_write(carl);
        proxy.itself->freeze(link::test::FaultProxy::Direction::to_client, false);
        proxy.itself->cut_all();
    });
    BOOST_REQUIRE(loop.until([&] { return !d.players.contains(carl); })); // it leaves once it knows
    BOOST_TEST(loop.call([&] { return d.answers[msg::EconomyResult::ok]; }) == 1U);
    BOOST_TEST(loop.call([&] { return d.refused.size() + d.whole_states; }) == 0U);
    BOOST_TEST(server.count("mail") == 1);
    BOOST_TEST(server.disk(carl).money == 700);
    BOOST_TEST(server.disk(carl).held_by == 0U);
    BOOST_TEST(money() == 3000);
}

// A character on its way to a map when a letter comes: its map is told once it has it. Nowhere: it finds it when it comes.
BOOST_FIXTURE_TEST_CASE(a_letter_for_one_who_is_not_there, Post)
{
    b.leave(bob);
    BOOST_REQUIRE(b.settled());
    loop.call([&] { a.post(maria, "Bob", 1); });
    BOOST_REQUIRE(a.settled());
    auto const epoch = login.give(bob, 13, map_b).value();
    loop.call([&] { a.post(maria, "Bob", 2, 0, 0, 86'400, 3600); });
    BOOST_REQUIRE(a.settled());
    BOOST_REQUIRE(loop.until([&] { return b.too_early >= 2; })); // told, and told again
    BOOST_TEST(loop.call([&] { return b.notices.size(); }) == 0U);
    auto const image = b.peer.ask(msg::LoadCharacter{bob, epoch}).value().image;
    BOOST_TEST(image.mail.unread == 1U);
    BOOST_TEST(image.mail.next_pending);
    BOOST_REQUIRE((b.enter(bob, epoch) == msg::LoadResult::ok));
    BOOST_REQUIRE(loop.until([&] { return b.notices.size() == 1; }));
    BOOST_TEST((b.notices[0].kind == msg::NoticeKind::mail_pending));
    BOOST_TEST(b.notices[0].delay > 3500U);
    BOOST_TEST(b.notices[0].delay <= 3600U);
}

// The map he was given to falls before it heard: the next one finds the letter with him.
BOOST_FIXTURE_TEST_CASE(a_letter_and_the_fall_of_his_map, Post)
{
    b.leave(bob);
    BOOST_REQUIRE(b.settled());
    BOOST_REQUIRE(login.give(bob, 13, map_b).has_value());
    loop.call([&] { a.post(maria, "Bob", 1); });
    BOOST_REQUIRE(a.settled());
    BOOST_REQUIRE(loop.until([&] { return b.too_early >= 1; }));
    BOOST_REQUIRE(login.dead(map_b));
    auto const epoch = login.give(bob, 13, map_a).value();
    BOOST_TEST(a.peer.ask(msg::LoadCharacter{bob, epoch}).value().image.mail.unread == 1U);
    BOOST_TEST(loop.call([&] { return b.notices.size(); }) == 0U);
}

BOOST_FIXTURE_TEST_CASE(a_letter_while_the_disk_refuses, Post)
{
    {
        Faults const refuses{{.fail_write = true}, server.dir.path()};
        loop.call([&] { a.post(maria, "Bob", 100, sword); });
        std::this_thread::sleep_for(300ms);
        BOOST_TEST(loop.call([&] { return a.players.at(maria).acts; }));
        BOOST_TEST(loop.call([&] { return b.notices.size() + a.answers.size(); }) == 0U);
    }
    BOOST_REQUIRE(a.settled());
    BOOST_TEST((a.state(maria) == World::State{1, 900}));
    BOOST_TEST(server.count("mail") == 1);
    BOOST_TEST(money() == 2000);
}

// The store falls once it is written, before it is said: a new era, and she is read as she is.
BOOST_AUTO_TEST_CASE(a_letter_and_a_fall)
{
    Post p;
    Proxy const proxy{p.loop, p.server.port};
    World d{p.loop, new_key(), {proxy.itself->port(), p.server.key.fingerprint(), link::Transport::network}};
    p.login.know({Login::process(map_a, PeerRole::map, 1, p.a.peer.key), Login::process(map_b, PeerRole::map, 1, p.b.peer.key),
        Login::process(2010, PeerRole::map, 1, d.peer.key)});
    BOOST_REQUIRE(d.peer.connected());
    auto const carl = p.server.make("Carl", 14);
    p.enter(carl, 14, d, 2010);
    p.mute(proxy);
    p.loop.call([&] { d.post(carl, "Bob", 300); });
    BOOST_REQUIRE(p.loop.until([&] { return p.b.notices.size() == 1; }));
    BOOST_TEST(p.loop.call([&] { return d.players.at(carl).acts; }));
    p.server.stop();
    p.loop.call([&] {
        proxy.itself->freeze(link::test::FaultProxy::Direction::to_client, false);
        proxy.itself->cut_all();
    });
    p.server.start();
    BOOST_REQUIRE(p.loop.until([&] { return d.eras == 1 && !d.players.contains(carl); }));
    BOOST_REQUIRE(d.settled());
    p.enter(carl, 14, d, 2010);
    BOOST_TEST(d.state(carl)->money == 700);
    BOOST_TEST(p.server.count("mail") == 1);
    BOOST_TEST(p.money() == 3000);
}

// One has lost its item: the other ends all the same, and the log says it once, however often the clock looks.
BOOST_AUTO_TEST_CASE(a_damaged_auction_holds_up_no_other)
{
    Post p{[](VaultServiceOptions& options) { options.old_mail_every = 20ms; }};
    auto const thing = [&](std::int64_t which) { return *std::ranges::find(p.a.players.at(p.maria).rows.item, which, &gen::ItemRow::item_id); };
    auto const count_lines = [&](std::string_view what) {
        std::lock_guard const lock{p.server.mutex};
        std::size_t out = 0;
        for (auto at = p.server.lines.find(what); at != std::string::npos; at = p.server.lines.find(what, at + 1))
            ++out;
        return out;
    };
    {
        auto db = store::Database::open(p.server.dir / "store.db", {.create = false});
        BOOST_REQUIRE(db->exec("INSERT INTO item_holder (holder_kind, holder_id, realm_id) VALUES (3, 900, 1)").has_value());
        BOOST_REQUIRE(db->exec("INSERT INTO auction (auction_id, realm_id, seller_id, house, start_bid, cut_permille, expire_at, mail_stays) VALUES (900, 1, ?, 0, 1, 50, 1, 60)",
            p.maria).has_value());
    }
    BOOST_CHECK(p.loop.until([&] { return count_lines("cannot be ended") == 1; }));
    p.loop.call([&] { p.a.sell(p.maria, thing(p.sword), 100, 0, 1, 40, 100); }); // over in a second
    BOOST_REQUIRE(p.loop.until([&] { return p.a.notices.size() >= 1; }));
    BOOST_TEST((p.a.notices[0].kind == msg::NoticeKind::auction_expired));
    BOOST_TEST(p.mailbox(p.a, p.maria, 1).at(0).items.item.at(0).item_id == p.sword);
    std::this_thread::sleep_for(300ms); // some fifteen looks
    BOOST_TEST(count_lines("cannot be ended") == 1U);
    BOOST_TEST(count_lines("do not end, tried again") == 0U);
    BOOST_TEST(count_lines("has no item") == 1U);
    BOOST_TEST(count_lines("0 sold, 0 not") == 0U);
    BOOST_TEST(p.server.count("auction") == 1);
}

// Her account is erased while a map has her: it gives her back first. What he sent her to be paid for is his again, and he is told.
BOOST_AUTO_TEST_CASE(an_account_is_erased_once_the_maps_let_go)
{
    Post p{times({.other_leaves = 100ms})};
    p.loop.call([&] { p.a.post(p.maria, "Bob", 0, p.sword, 0); });
    BOOST_REQUIRE(p.loop.until([&] { return p.b.notices.size() == 1; }));
    auto const letter = p.mailbox(p.b, p.bob, 1).at(0);
    p.loop.call([&] { p.b.take_item(p.bob, letter, letter.items.item.at(0)); });
    BOOST_REQUIRE(p.b.settled());
    p.loop.call([&] { p.b.post(p.bob, "Maria", 0, p.sword, 200); }); // 200 to pay
    BOOST_REQUIRE(p.loop.until([&] { return p.a.notices.size() == 1; }));

    auto const ask = [&] { return p.login.peer.ask(msg::AccountErase{.account = 12}).value(); };
    p.loop.call([&] { p.a.obeys = false; });
    auto const first = ask();
    BOOST_TEST(!first.done);
    BOOST_TEST(first.why_not == "one of its characters is still in the world");
    std::this_thread::sleep_for(150ms);
    BOOST_TEST(!ask().done);
    BOOST_REQUIRE(p.asked(p.a, 1)); // it did not leave by itself
    BOOST_TEST(p.server.disk(p.maria).name == "Maria");
    p.a.leave(p.maria);
    BOOST_REQUIRE(p.a.settled());
    auto erased = ask();
    BOOST_TEST(erased.done);
    BOOST_TEST(erased.characters == 1U);
    BOOST_TEST(p.server.count("character_identity") == 1);
    BOOST_REQUIRE(p.loop.until([&] { return p.b.notices.size() == 2; }));
    auto const back = p.mailbox(p.b, p.bob, 2).at(0); // before the one he emptied
    BOOST_TEST(back.returned);
    BOOST_TEST(back.cod == 0U);
    BOOST_TEST(back.sender == p.maria); // nobody has this number any more
    BOOST_TEST(back.items.item.at(0).item_id == p.sword);
    BOOST_TEST(p.b.peer.ask(msg::NameQuery{.characters = {p.maria}}).value().names.at(0).name.empty());
    BOOST_REQUIRE((p.login.reserve(p.maria, 12, 90) == msg::ReserveResult::not_found));

    // A map that is gone holds nobody back.
    p.login.dead(map_b);
    BOOST_TEST(p.login.peer.ask(msg::AccountErase{.account = 13}).value().done);
    BOOST_TEST(p.server.count("character_identity") == 0);
    BOOST_TEST(p.server.count("item") == 0);
}

BOOST_AUTO_TEST_CASE(a_letter_that_is_too_old_comes_back)
{
    Post p{[](VaultServiceOptions& options) { options.old_mail_every = 50ms; }};
    p.loop.call([&] { p.a.post(p.maria, "Bob", 100, p.sword, 0, 1); });
    BOOST_REQUIRE(p.loop.until([&] { return p.a.notices.size() == 1; }));
    auto const back = p.mailbox(p.a, p.maria, 1).at(0);
    BOOST_TEST(back.returned);
    BOOST_TEST(back.sender == p.bob);
    BOOST_TEST(back.items.item.at(0).item_id == p.sword);
    p.mailbox(p.b, p.bob, 0);
    BOOST_TEST(p.money() == 2000);
}

BOOST_AUTO_TEST_CASE(a_start_of_the_store_is_a_new_era)
{
    Play p;
    auto const maria = p.server.make("Maria", 12);
    auto const bob = p.server.make("Bob", 13);
    p.enter(maria, 12, p.a, map_a);
    p.enter(bob, 13, p.b, map_b);
    p.a.play(maria);
    BOOST_REQUIRE(p.a.settled());
    p.server.stop(); // no time for the maps
    BOOST_TEST(p.server.disk(maria).held_by == map_a);
    p.a.play(maria); // never written
    p.server.start();
    BOOST_REQUIRE(p.loop.until([&] { return p.a.eras == 1 && p.b.eras == 1; }));
    BOOST_TEST(!p.a.state(maria).has_value());
    BOOST_TEST(p.loop.call([&] { return p.a.outbox->empty(); }));
    BOOST_TEST(p.enter(maria, 12, p.b, map_b) == 3U);
    BOOST_TEST((p.b.state(maria) == World::State{1, 1000}));
}

BOOST_AUTO_TEST_CASE(a_planned_stop_waits_for_the_last_writes)
{
    Play p;
    auto const maria = p.server.make("Maria", 12);
    p.enter(maria, 12, p.a, map_a);
    {
        Faults const slow{{.sync_delay = 100ms}, p.server.dir.path()};
        p.a.play(maria);
        p.a.leave(maria);
        p.server.stop(20s);
    }
    BOOST_TEST(p.server.disk(maria).xp == 1);
    BOOST_TEST(p.server.disk(maria).held_by == 0U);
    BOOST_TEST(p.loop.call([&] { return p.a.outbox->empty(); }));
}

// A map that never finishes does not hold it beyond the time it was given.
BOOST_AUTO_TEST_CASE(a_stop_ends_in_its_time)
{
    Play p;
    Peer deaf{p.loop, p.key_c, PeerRole::map, p.server.address(), [](auto const&) {}};
    deaf.reconnector->start();
    BOOST_REQUIRE(deaf.connected());
    std::this_thread::sleep_for(50ms);
    auto const begin = std::chrono::steady_clock::now();
    p.server.stop(4s);
    auto const took = std::chrono::steady_clock::now() - begin;
    BOOST_TEST((took >= 900ms));
    BOOST_TEST((took < 4s));
}
