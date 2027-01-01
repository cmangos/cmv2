// SPDX-License-Identifier: MIT
// What a world stands on, that its clients do not see: what is due, the one door to the fields, the names of the entities, the maps, who sees
// what, the commands.
#define BOOST_TEST_MODULE map_entities
#include <boost/test/included/unit_test.hpp>

#include "map/tests/Partings.h"
#include "map/world/Commands.h"
#include "map/world/Shared.h"
#include "map/world/Sight.h"

#include "game/client/Languages.h"
#include "game/client/packets/Chat.h"
#include "game/client/packets/Update.h"

#include <algorithm>
#include <filesystem>
#include <map>
#include <ranges>
#include <set>
#include <string>
#include <vector>

using namespace cm;
using namespace cm::map;
using namespace cm::map::world;
using namespace std::chrono_literals;
using client::Field;
using client::Opcode;
using link::Expansion;

namespace
{

struct Sent
{
    std::vector<std::uint64_t> to;
    Opcode opcode{};
    Bytes body;
};

struct Realm // without players: its maps are made here
{
    explicit Realm(Expansion version = Expansion::wotlk)
        : scope(version), shared{.version = version, .tables = std::make_shared<Tables>(), .log = log,
              .handlers = {.send = [this](std::span<const std::uint64_t> to, Opcode opcode, Bytes const& body) { sent.push_back({{to.begin(), to.end()}, opcode, body}); },
                  .logged_out = [](Guid) {}, .flooded = [](Guid, std::string_view) {}},
              .rules = {}}
    {
        shared.now = Clock::time_point{1000h};
    }
    // As the world does it, on one map.
    void turn(MapCopy& m)
    {
        shared.now += 100ms;
        shared.holds = true;
        m.run_deadlines();
        for (auto const step : {Step::act, Step::sight})
            for (auto const system : shared.subjects.steps(step))
                system(m);
        shared.release();
        for (auto const system : shared.subjects.steps(Step::send))
            system(m);
    }
    // One that is seen, and one that looks besides.
    static Fields fields(std::uint64_t guid)
    {
        Fields out;
        out.set_guid(Field::OBJECT_FIELD_GUID, guid);
        out.set(Field::UNIT_FIELD_HEALTH, 50);
        out.set_float(Field::OBJECT_FIELD_SCALE_X, 1); // its body, as the world gives it before anybody sees it
        out.set_float(Field::UNIT_FIELD_BOUNDINGRADIUS, 0.389F);
        out.set_float(Field::UNIT_FIELD_COMBATREACH, 1.5F);
        out.told();
        return out;
    }
    static void made(MapCopy& m, entt::entity entity)
    {
        m.registry().emplace<Character>(entity); // the subjects make it from its rows
        for (auto const hook : m.shared().subjects.entering())
            hook(m, entity);
        for (auto const hook : m.shared().subjects.landing())
            hook(m, entity);
    }
    entt::entity thing(MapCopy& m, std::uint64_t guid, float x = 0)
    {
        auto const entity = m.add(guid, {x, 0, 0, 0}, fields(guid));
        made(m, entity);
        return entity;
    }
    entt::entity looker(MapCopy& m, std::uint64_t guid, float x = 0)
    {
        auto const entity = thing(m, guid, x);
        m.registry().emplace<Client>(entity, Client{.session = 100 + guid, .account = {}, .account_at = shared.now});
        m.registry().emplace<Sight>(entity);
        return entity;
    }
    // What this session was told of who comes and goes: +2 -3, and x3 when it left the map...
    std::vector<std::string> sights(std::uint64_t session) const
    {
        std::vector<std::string> out;
        for (auto const& one : sent)
        {
            if (one.opcode == Opcode::SMSG_DESTROY_OBJECT && std::ranges::contains(one.to, session))
                out.push_back("x" + std::to_string(cm::map::test::destroyed(one.body)));
            if (one.opcode != Opcode::SMSG_UPDATE_OBJECT || !std::ranges::contains(one.to, session) || client::read_values_update(one.body))
                continue;
            auto const blocks = client::read_update_blocks(one.body).value();
            for (auto const gone : blocks.out_of_range)
                out.push_back("-" + std::to_string(gone));
            for (auto const& created : blocks.created)
                out.push_back("+" + std::to_string(created.guid));
        }
        return out;
    }

    client::VersionOf scope;
    cm::log::Log log;
    std::vector<Sent> sent;
    Shared shared;
};

using Texts = std::vector<std::string>;

} // namespace

BOOST_AUTO_TEST_SUITE(later)

BOOST_AUTO_TEST_CASE(what_is_due_comes_in_its_order_and_once)
{
    Deadlines all;
    Clock::time_point const start{1h};
    auto const nothing = [](MapCopy&, entt::entity, Deadline const&) {};
    auto const third = all.add(start + 30ms, {.guid = 1, .generation = 1}, nothing);
    auto const second = all.add(start + 20ms, {.guid = 9, .generation = 1}, nothing);
    auto const first = all.add(start + 20ms, {.guid = 2, .generation = 1}, nothing); // the same time: by GUID
    auto const after = all.add(start + 20ms, {.guid = 9, .generation = 1}, nothing); // the same one: as they were added
    auto const last = all.add(start + 31ms, {.guid = 1, .generation = 1}, nothing);
    std::vector<Deadline> due;
    all.take(start + 19ms, due);
    BOOST_TEST(due.empty());
    all.take(start + 30ms, due);
    std::vector<std::uint64_t> numbers;
    for (auto const& one : due)
        numbers.push_back(one.number);
    BOOST_TEST(numbers == (std::vector<std::uint64_t>{first, second, after, third}), boost::test_tools::per_element());
    BOOST_TEST(all.size() == 1U);
    due.clear();
    all.take(start + 1h, due);
    BOOST_REQUIRE(due.size() == 1U);
    BOOST_TEST(due[0].number == last);
    BOOST_TEST(due[0].at.time_since_epoch().count() == (start + 31ms).time_since_epoch().count()); // when it was due, not when it is taken
}

BOOST_AUTO_TEST_CASE(what_was_due_to_one_that_is_gone_is_not_done_to_the_next)
{
    Realm realm;
    MapCopy m{realm.shared, {}};
    static int done = 0;
    done = 0;
    auto const count = [](MapCopy& map, entt::entity entity, Deadline const&) {
        ++done;
        map.later(map.now(), entity, [](MapCopy&, entt::entity, Deadline const&) { ++done; }); // due at once, and yet not in this turn
    };
    m.later(realm.shared.now + 50ms, realm.thing(m, 5), count);
    m.remove(m.find(5));
    realm.thing(m, 5); // the same GUID, and perhaps the same entity
    realm.turn(m);
    BOOST_TEST(done == 0);
    m.later(realm.shared.now + 50ms, m.find(5), count);
    realm.turn(m);
    BOOST_TEST(done == 1);
    realm.turn(m);
    BOOST_TEST(done == 2);
}

// Given up, then asked again: its 20 seconds begin again.
BOOST_AUTO_TEST_CASE(a_logout_that_was_given_up_ends_nothing)
{
    client::VersionOf const scope{Expansion::tbc};
    cm::log::Log log;
    std::vector<Guid> out;
    World all{Expansion::tbc, std::make_shared<Tables>(), log,
        World::Handlers{.send = [](std::span<const std::uint64_t>, Opcode, Bytes const&) {}, .logged_out = [&](Guid guid) { out.push_back(guid); },
            .flooded = [](Guid, std::string_view) {}}};
    Clock::time_point now{1000h};
    Character who;
    who.identity.guid = 1;
    who.identity.race = 1;
    who.identity.class_id = 1;
    BOOST_REQUIRE(all.enter(101, who, {}, now));
    auto const say = [&](Opcode opcode) { all.packet(1, client::wire(opcode).value(), {}, now); };
    say(Opcode::CMSG_LOGOUT_REQUEST);
    all.turn(now += 10s);
    say(Opcode::CMSG_LOGOUT_CANCEL);
    say(Opcode::CMSG_LOGOUT_REQUEST);
    all.turn(now += 15s); // 25 since the first
    BOOST_TEST(out.empty());
    all.turn(now += 5s);
    BOOST_TEST((out == std::vector<Guid>{1}));
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(entities)

BOOST_AUTO_TEST_CASE(a_name_is_of_one_entity_and_never_of_the_next)
{
    Realm realm;
    MapCopy m{realm.shared, {}};
    auto const first = m.ref(realm.thing(m, 5));
    BOOST_TEST((m.find(first) == m.find(5)));
    BOOST_TEST(!EntityRef{});
    m.remove(m.find(5));
    BOOST_TEST((m.find(first) == entt::null));
    std::set<std::uint32_t> generations{first.generation};
    for (int i = 0; i < 10'000; ++i) // more than an entt::entity counts before it is the same again
    {
        auto const next = m.ref(realm.thing(m, 5));
        BOOST_REQUIRE(generations.insert(next.generation).second);
        BOOST_REQUIRE((m.find(first) == entt::null));
        m.remove(m.find(5));
    }
    // One that comes again without having left takes the place of the first.
    auto const before = m.ref(realm.thing(m, 5));
    realm.thing(m, 5);
    BOOST_TEST((m.find(before) == entt::null));
    BOOST_TEST(m.size() == 1U);
}

// Compares, writes, marks: told once, at the end of the turn, whatever happened to it meanwhile.
BOOST_AUTO_TEST_CASE(the_one_door_to_the_fields)
{
    Realm realm;
    MapCopy m{realm.shared, {}};
    auto const one = realm.looker(m, 1);
    auto const other = realm.looker(m, 2);
    realm.turn(m);
    realm.sent.clear();
    BOOST_TEST(!m.set(one, Field::UNIT_FIELD_HEALTH, 50, {})); // it was so
    realm.turn(m);
    BOOST_TEST(realm.sent.empty());
    BOOST_TEST(m.set(one, Field::UNIT_FIELD_HEALTH, 40, m.by(other))); // whoever asks, it is the same
    BOOST_TEST(m.set(one, Field::UNIT_FIELD_HEALTH, 30, {}));
    BOOST_TEST(m.set(one, Field::PLAYER_FIELD_COINAGE, 7, m.by(one)));
    BOOST_TEST(m.get(one, Field::UNIT_FIELD_HEALTH) == 30U);
    BOOST_TEST(realm.sent.empty()); // not before the end of the turn
    realm.turn(m);
    BOOST_REQUIRE(realm.sent.size() == 2U);
    BOOST_TEST((realm.sent[0].to == std::vector<std::uint64_t>{101}));
    BOOST_TEST((realm.sent[1].to == std::vector<std::uint64_t>{102}));
    auto const mine = client::read_values_update(realm.sent[0].body).value();
    auto const its = client::read_values_update(realm.sent[1].body).value();
    BOOST_TEST(std::ranges::count(mine.set, true) == 2);
    BOOST_TEST(std::ranges::count(its.set, true) == 1); // its money is its own business
    BOOST_TEST(its.values.at(client::slot(Field::UNIT_FIELD_HEALTH)->position) == 30U);
    realm.sent.clear();
    realm.turn(m);
    BOOST_TEST(realm.sent.empty());
    // Changed, then gone.
    m.set(one, Field::UNIT_FIELD_HEALTH, 20, {});
    m.remove(one);
    realm.turn(m);
    BOOST_TEST((realm.sights(102) == Texts{"x1"}));
    BOOST_TEST(realm.sent.size() == 1U);
}

// What is seen needs no client, and what has none looks at nothing.
BOOST_AUTO_TEST_CASE(what_is_seen_is_not_always_a_player)
{
    Realm realm;
    MapCopy m{realm.shared, {}};
    realm.looker(m, 1);
    auto const thing = realm.thing(m, 2, 150);
    realm.thing(m, 3, 150);
    realm.turn(m);
    BOOST_TEST(realm.sent.empty());
    m.put(thing, {90, 0, 0, 0}); // it comes near one that does not move
    realm.turn(m);
    BOOST_TEST((realm.sights(101) == Texts{"+2"}));
    BOOST_TEST((watchers(m, thing, true) == std::vector<std::uint64_t>{101}));
    m.put(thing, {120, 0, 0, 0});
    realm.turn(m);
    BOOST_TEST(realm.sights(101).size() == 1U); // until 125
    m.put(thing, {131, 0, 0, 0});
    realm.turn(m);
    BOOST_TEST((realm.sights(101) == Texts{"+2", "-2"}));
    BOOST_TEST(watchers(m, thing, true).empty());
    // And who looks comes near one that does not move.
    m.put(m.find(1), {40, 0, 0, 0});
    realm.turn(m);
    BOOST_TEST((realm.sights(101) == Texts{"+2", "-2", "+2"}));
    m.remove(m.find(1));
    m.put(thing, {41, 0, 0, 0}); // nobody is there to see it any more
    BOOST_TEST(watchers(m, thing, true).empty());
}

// Any number of them in one turn, by what is due as by a packet: each client is told once of all that come.
BOOST_AUTO_TEST_CASE(several_come_and_go_in_one_turn)
{
    Realm realm;
    MapCopy m{realm.shared, {}};
    auto const one = realm.looker(m, 1);
    for (std::uint64_t guid = 10; guid < 15; ++guid)
        realm.thing(m, guid);
    realm.turn(m);
    BOOST_TEST((realm.sights(101) == Texts{"+10", "+11", "+12", "+13", "+14"}));
    realm.sent.clear();
    m.later(realm.shared.now, one, [](MapCopy& map, entt::entity, Deadline const&) {
        for (std::uint64_t guid = 10; guid < 13; ++guid)
            map.remove(map.find(guid));
        for (std::uint64_t guid = 20; guid < 23; ++guid)
        {
            auto const entity = map.add(guid, {1, 1, 0, 0}, Realm::fields(guid));
            Realm::made(map, entity);
        }
        map.remove(map.find(21)); // before anyone knew
    });
    realm.turn(m);
    BOOST_TEST((realm.sights(101) == Texts{"x10", "x11", "x12", "+20", "+22"}));
    BOOST_TEST(std::ranges::count(realm.sent, Opcode::SMSG_UPDATE_OBJECT, &Sent::opcode) == 1);
    BOOST_TEST(m.size() == 5U);
}

BOOST_AUTO_TEST_CASE(two_maps_and_two_copies_of_one_know_nothing_of_each_other)
{
    Realm realm;
    MapCopy first{realm.shared, {.map = 33, .copy = 1}};
    MapCopy second{realm.shared, {.map = 33, .copy = 2}};
    auto const here = realm.looker(first, 1);
    realm.looker(second, 2);
    realm.turn(first);
    realm.turn(second);
    BOOST_TEST(realm.sent.empty());
    BOOST_TEST((second.find(first.ref(here)) == entt::null));
    // The same GUID on the other map is another entity.
    auto const before = first.ref(here);
    first.remove(here);
    realm.looker(second, 1);
    BOOST_TEST((second.find(before) == entt::null));
    realm.turn(second);
    BOOST_TEST((realm.sights(102) == Texts{"+1"}));
}

// Through the edges of the cells, below zero too: whoever is within the distance, and nobody else.
BOOST_AUTO_TEST_CASE(who_is_around)
{
    Realm realm;
    MapCopy m{realm.shared, {}};
    std::uint64_t guid = 0;
    for (float x = -300; x <= 300; x += 23)
        for (float y = -300; y <= 300; y += 31)
            m.add(++guid, {x, y, 0, 0}, {});
    auto const check = [&] {
        for (float const range : {5.F, 25.F, 64.F, 100.F, 300.F})
            for (float const x : {-65.F, -0.5F, 0.F, 63.9F, 64.F})
            {
                std::set<std::uint64_t> found;
                m.around({x, x, 0, 0}, range, [&](Link const& one) { BOOST_TEST(found.insert(one.guid).second); });
                std::set<std::uint64_t> wanted;
                for (std::uint64_t i = 1; i <= guid; ++i)
                    if (within(m.place(m.find(i)), {x, x, 0, 0}, range))
                        wanted.insert(i);
                BOOST_TEST((found == wanted));
            }
    };
    check();
    for (std::uint64_t i = 1; i <= guid; ++i) // they all go elsewhere
    {
        auto const at = m.place(m.find(i));
        m.put(m.find(i), {-at.y + 7, at.x, 0, 0});
    }
    check();
}

BOOST_AUTO_TEST_CASE(two_subjects_do_not_take_the_same_thing)
{
    Realm realm;
    Subjects all;
    BOOST_CHECK_THROW(all.packet(Opcode::CMSG_MESSAGECHAT, [](MapCopy&, entt::entity, Packet const&) {}), std::logic_error);
    BOOST_CHECK_THROW(all.command({"gps", nullptr}), std::logic_error);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(commands)

BOOST_AUTO_TEST_CASE(what_follows_its_name)
{
    Arguments a{"  12 x 1.5 nan -3 70000  the rest of it  "};
    BOOST_TEST(a.number<std::uint32_t>().value() == 12U);
    BOOST_TEST(!a.number<std::uint32_t>());
    BOOST_TEST(a.number<float>().value() == 1.5F);
    BOOST_TEST(!a.number<float>());
    BOOST_TEST(!a.number<std::uint32_t>());
    BOOST_TEST(!a.number<std::uint16_t>());
    BOOST_TEST(a.word() == "the");
    BOOST_TEST(a.rest() == "rest of it");
    Arguments none{"   "};
    BOOST_TEST(none.word().empty());
    BOOST_TEST(none.rest().empty());
    BOOST_TEST(!none.number<int>());
}

// A game master's, a line of the log each time; to who is not one, there is no such command.
BOOST_AUTO_TEST_CASE(gps_is_a_game_masters)
{
    for (auto const version : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
    {
        client::VersionOf const scope{version};
        cm::log::Log log;
        Texts logged;
        auto const output = log.add_function({.pattern = "%v", .call = [&](cm::log::Level, std::string_view line) { logged.emplace_back(line.substr(0, line.find_last_not_of("\r\n") + 1)); }});
        std::map<std::uint64_t, Texts> lines;
        World all{version, std::make_shared<Tables>(), log,
            World::Handlers{.send =
                                [&](std::span<const std::uint64_t> to, Opcode opcode, Bytes const& body) {
                                    if (opcode == Opcode::SMSG_MESSAGECHAT)
                                        for (auto const session : to)
                                            lines[session].push_back(client::read_chat_line(opcode, body).value().text);
                                },
                .logged_out = [](Guid) {}, .flooded = [](Guid, std::string_view) {}}};
        Clock::time_point const now{1000h};
        for (Guid guid = 1; guid <= 3; ++guid) // a player, a moderator, a game master
        {
            Character who;
            who.identity.guid = guid;
            who.identity.name = "Zoe";
            who.identity.race = 1;
            who.identity.class_id = 1;
            who.place.map_id = 1;
            who.place.zone_id = 14;
            who.place.pos_x = 10.5;
            BOOST_REQUIRE(all.enter(100 + guid, who, {.account = 7, .security = static_cast<std::uint8_t>(guid - 1), .expansion = version, .mute_remaining_s = 0, .flags = 0}, now));
        }
        auto const say = [&](Guid guid, std::string const& text) {
            lines.clear();
            logged.clear();
            all.packet(guid, client::wire(Opcode::CMSG_MESSAGECHAT).value(),
                client::write_chat_request({.type = client::ChatType::CHAT_MSG_SAY, .language = client::language_common, .target = {}, .text = text}).value(), now);
            log.flush();
        };
        say(3, ".gps");
        BOOST_TEST((lines == std::map<std::uint64_t, Texts>{{103, {"Map 1, copy 0, zone 14.", "X 10.500, Y 0.000, Z 0.000, facing 0.000."}}}));
        BOOST_TEST((logged == Texts{"chat command of Zoe (character 3, account 7) on map 1 at 10.5 0.0 0.0: .gps"}));
        say(3, ".GPS now");
        BOOST_TEST(lines[103].size() == 2U);
        BOOST_TEST(logged.at(0).ends_with(": .GPS now"));
        say(2, ".gps please");
        BOOST_TEST((lines == std::map<std::uint64_t, Texts>{{102, {"There is no such command."}}}));
        BOOST_TEST((logged == Texts{"chat command, refused, of Zoe (character 2, account 7) on map 1 at 10.5 0.0 0.0: .gps"}));
        say(3, ".password secret");
        BOOST_TEST((lines == std::map<std::uint64_t, Texts>{{103, {"There is no such command."}}}));
        BOOST_TEST(!logged.at(0).contains("secret"));
        // The beginning of its name is enough, but when several begin so.
        say(3, ".Gp now");
        BOOST_TEST(lines[103].size() == 2U);
        BOOST_TEST(logged.at(0).ends_with(": .Gp now (.gps)"));
        say(3, ".re");
        BOOST_TEST((lines == std::map<std::uint64_t, Texts>{{103, {".reputation", ".resettalents", ".revive"}}}));
        BOOST_TEST(logged.at(0).starts_with("chat command, refused,"));
        say(2, ".re");
        BOOST_TEST((lines == std::map<std::uint64_t, Texts>{{102, {"There is no such command."}}}));
        say(2, ".gp");
        BOOST_TEST((lines == std::map<std::uint64_t, Texts>{{102, {"There is no such command."}}}));
        say(3, ".gpss");
        BOOST_TEST((lines == std::map<std::uint64_t, Texts>{{103, {"There is no such command."}}}));
        say(1, ".gps");
        BOOST_TEST(lines.size() == 3U); // said, and heard
        BOOST_TEST(logged.empty());
    }
}

BOOST_AUTO_TEST_SUITE_END()
