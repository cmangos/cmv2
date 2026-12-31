// SPDX-License-Identifier: MIT
// What happens on a map, heard once it is done: by whom, in what order, and by listeners that add, stop and set off others.
#include "map/tests/DuelPlay.h"

#include "game/client/packets/Combat.h"

#include "map/world/Blows.h"
#include "map/world/Death.h"
#include "map/world/Fighting.h"
#include "map/world/Happenings.h"

#include <iostream>
#include <memory>

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;
using namespace cm::map::world;

namespace cm::map::test
{

using Texts = std::vector<std::string>;
inline auto const in_order = boost::test_tools::per_element();

class Listening : public Two
{
public:
    explicit Listening(Expansion given = Expansion::wotlk) : Two(given)
    {
        for (Guid const one : {1, 2})
            for (auto const spell : {id::sleep, id::mud_too})
                learn(map(one), entity(one), spell);
    }
    // All that happens on the map of 1, in words.
    void listen_to_all()
    {
        auto& m = map(1);
        all.push_back(listen<AuraPut>(m, [this](MapCopy&, AuraPut const& it) { say(std::format("{}{} on {} by {}", it.again ? "again " : "", it.spell, it.on.guid, it.caster)); }));
        all.push_back(listen<AuraGone>(m, [this](MapCopy&, AuraGone const& it) { say(std::format("{} off {}, {}", it.spell, it.on.guid, static_cast<int>(it.why))); }));
        all.push_back(listen<Struck>(m, [this](MapCopy&, Struck const& it) {
            say(std::format("{} strikes {}: {}{}{}", it.by.guid, it.on.guid, it.taken.lost, it.hit.missed ? " missed" : "", it.taken.lost_the_duel ? " lost" : it.taken.died ? " died" : ""));
        }));
        all.push_back(listen<CombatBegan>(m, [this](MapCopy&, CombatBegan const& it) { say(std::format("{} fights {}", it.who.guid, it.with.guid)); }));
        all.push_back(listen<CombatEnded>(m, [this](MapCopy&, CombatEnded const& it) { say(std::format("{} is calm", it.who.guid)); }));
        all.push_back(listen<Died>(m, [this](MapCopy&, Died const& it) { say(std::format("{} died by {}", it.who.guid, it.by.guid)); }));
        all.push_back(listen<LivesAgain>(m, [this](MapCopy&, LivesAgain const& it) { say(std::format("{} lives", it.who.guid)); }));
    }
    void say(std::string line) { lines.push_back(std::move(line)); }
    using Two::say;
    Texts take() { return std::exchange(lines, {}); }
    // Something small that happens: 3 dies, or lives again.
    void toggle()
    {
        type(3, life_of(map(3), entity(3)) == Life::alive ? ".die" : ".revive");
    }

    Texts lines;
    std::vector<Receipt> all;
};

} // namespace cm::map::test

BOOST_AUTO_TEST_SUITE(happenings)

BOOST_DATA_TEST_CASE(what_is_heard_of_a_duel, each_version, version)
{
    Listening play{version};
    play.fight();
    play.listen_to_all();
    play.cast(1, id::sleep, 2);
    play.turn();
    BOOST_TEST(play.take() == (Texts{"1 fights 2", "2 fights 1", "60013 on 2 by 1"}), in_order);
    play.cast(1, id::sleep, 2);
    play.turn();
    BOOST_TEST(play.take() == Texts{"again 60013 on 2 by 1"}, in_order);
    auto& m = play.map(1);
    strike(m, {.by = play.entity(1), .on = play.entity(2), .hit = {.kind = Hit::Kind::magic, .spell = id::fireball, .damage = 5}});
    BOOST_TEST(play.take().empty()); // it is not over: here, a step of the turn
    play.turn();
    BOOST_TEST(play.take() == (Texts{"60013 off 2, 2", "1 strikes 2: 5"}), in_order);
    play.cast(1, id::mud_too, 2);
    play.turn();
    (void)play.take();
    strike(m, {.by = play.entity(2), .on = play.entity(1), .hit = {.missed = client::Miss::parried}});
    auto const health = play.field(2, Field::UNIT_FIELD_HEALTH);
    strike(m, {.by = play.entity(1), .on = play.entity(2), .hit = {.kind = Hit::Kind::magic, .spell = id::fireball, .damage = 1'000'000}});
    play.turn();
    BOOST_TEST(play.take() == (Texts{"2 strikes 1: 0 missed", "60014 off 2, 0", "1 is calm", "7267 on 2 by 2", std::format("1 strikes 2: {} lost", health - 1)}), in_order);
    play.wait(8s);
    BOOST_TEST(play.take() == Texts{"2 is calm"}, in_order);
    play.wait(8s);
    BOOST_TEST(play.take() == Texts{"7267 off 2, 1"}, in_order);
    play.toggle();
    play.toggle();
    BOOST_TEST(play.take() == (Texts{"3 died by 0", "3 lives"}), in_order);
}

BOOST_AUTO_TEST_CASE(the_receipt_is_all_that_holds_it)
{
    Listening play;
    int heard = 0;
    {
        auto const its = listen<Died>(play.map(1), [&](MapCopy&, Died const&) { ++heard; });
        BOOST_TEST(its.listens());
        play.toggle();
        BOOST_TEST(heard == 1);
        play.toggle();
    }
    play.toggle();
    BOOST_TEST(heard == 1);
    // The last word is the map's: a receipt may outlive it.
    auto last = listen<Died>(play.map(1), [&](MapCopy&, Died const&) { ++heard; });
    for (Guid const one : {1, 2, 3})
        play.world->remove(one);
    BOOST_TEST(!last.listens());
    last.drop();
    BOOST_TEST(heard == 1);
}

BOOST_AUTO_TEST_CASE(each_map_has_its_own)
{
    Listening play;
    play.type(3, ".go 0 0 0 1");
    play.turn();
    play.say(3, Opcode::MSG_MOVE_WORLDPORT_ACK);
    play.turn();
    BOOST_TEST_REQUIRE(&play.map(3) != &play.map(1));
    Texts heard;
    auto const here = listen<Died>(play.map(1), [&](MapCopy&, Died const& it) { heard.push_back(std::format("here {}", it.who.guid)); });
    auto const there = listen<Died>(play.map(3), [&](MapCopy&, Died const& it) { heard.push_back(std::format("there {}", it.who.guid)); });
    play.type(3, ".die");
    play.type(1, ".die");
    BOOST_TEST(heard == (Texts{"there 3", "here 1"}), in_order);
}

BOOST_AUTO_TEST_CASE(listeners_that_add_stop_and_set_off_others)
{
    Listening play;
    auto& m = play.map(1);
    Texts heard;
    Receipt first;
    Receipt second;
    Receipt third;
    Receipt lives;
    first = listen<Died>(m, [&](MapCopy& on, Died const& it) {
        heard.emplace_back("first");
        first.drop();  // itself
        second.drop(); // the next one, that this death was for too
        third = listen<Died>(on, [&](MapCopy&, Died const&) { heard.emplace_back("third"); }); // not for this one
        lives = listen<LivesAgain>(on, [&](MapCopy&, LivesAgain const&) { heard.emplace_back("lives"); });
        auto const who = on.find(it.who);
        revive(on, who, {.health = 5});
        heard.push_back(life_of(on, who) == Life::alive ? "revived" : "?"); // told later, not inside
        die(on, who);
        heard.emplace_back("end of first");
    });
    second = listen<Died>(m, [&](MapCopy&, Died const&) { heard.emplace_back("second"); });
    play.toggle();
    BOOST_TEST(heard == (Texts{"first", "revived", "end of first", "lives", "third"}), in_order);
    // Two things in one action: who begins to listen when the first is told does not hear of the second, that was done before.
    auto const who = play.entity(3);
    first.drop();
    third.drop();
    lives = listen<LivesAgain>(m, [&](MapCopy& on, LivesAgain const&) {
        heard.emplace_back("lives");
        third = listen<Died>(on, [&](MapCopy&, Died const&) { heard.emplace_back("late"); });
    });
    auto const other = listen<Died>(m, [&](MapCopy&, Died const&) { heard.emplace_back("in time"); });
    heard.clear();
    revive(m, who, {.health = 5});
    die(m, who);
    play.turn();
    BOOST_TEST(heard == (Texts{"lives", "in time"}), in_order);
}

BOOST_AUTO_TEST_CASE(what_sets_itself_off_is_cut)
{
    std::string log; // before the log of the map, that may write in it as long as it is there
    Listening play;
    play.log.add_function({.call = [&](cm::log::Level, std::string_view line) { log += line; }});
    int died = 0;
    auto const again = listen<Died>(play.map(1), [&](MapCopy& m, Died const& it) {
        ++died;
        revive(m, m.find(it.who), {.health = 5});
        die(m, m.find(it.who));
    });
    play.toggle();
    BOOST_TEST(died == Happenings::deepest + 1);
    play.log.flush();
    BOOST_TEST(log.contains("sets itself off without an end"));
    // Wide rather than deep.
    died = 0;
    std::vector<Receipt> many;
    for (int i = 0; i < 9; ++i)
        many.push_back(listen<Died>(play.map(1), [&](MapCopy& m, Died const& it) {
            ++died;
            revive(m, m.find(it.who), {.health = 5});
            die(m, m.find(it.who));
        }));
    play.type(3, ".revive");
    play.toggle();
    BOOST_TEST(died <= static_cast<int>(Happenings::most_in_turn + 1) * 10);
    BOOST_TEST(died > 1000);
    // And the map goes on.
    many.clear();
    died = 0;
    play.type(3, ".revive");
    play.toggle();
    BOOST_TEST(died == Happenings::deepest + 1);
}

BOOST_AUTO_TEST_CASE(who_leaves_is_heard_of_when_it_is_gone)
{
    Listening play;
    play.fight();
    strike(play.map(1), {.by = play.entity(1), .on = play.entity(2), .hit = {.damage = 5}});
    play.turn();
    int calm = 0;
    auto const its = listen<CombatEnded>(play.map(1), [&](MapCopy& m, CombatEnded const& it) {
        ++calm;
        BOOST_TEST((it.who.guid != 1 || m.find(it.who) == entt::null));
    });
    play.world->remove(1);
    BOOST_TEST(calm == 2);
}

// A subject: on every map, for good. And what is set off just before a blow, told before it.
BOOST_AUTO_TEST_CASE(subjects_hear_and_strike_first)
{
    Listening play;
    play.fight();
    static Texts heard;
    heard.clear();
    auto& subjects = shared_of(*play.world).subjects;
    subjects.hears<Struck>([](MapCopy&, Struck const& it) { heard.push_back(std::format("struck {}", it.hit.damage)); });
    subjects.strikes([](MapCopy& m, Blow const& blow) {
        heard.push_back(std::format("before {}", blow.hit.damage));
        if (!blow.hit.by_a_proc)
            strike(m, {.by = blow.by, .on = blow.on, .hit = {.kind = Hit::Kind::magic, .spell = id::fireball, .by_a_proc = true, .damage = 3}});
    });
    auto& m = play.map(1);
    play.told.clear();
    auto const blow = [&](std::uint32_t damage) {
        return strike(m, {.by = play.entity(1), .on = play.entity(2), .hit = {.kind = Hit::Kind::magic, .spell = id::strike, .damage = damage}});
    };
    blow(10);
    play.turn();
    BOOST_TEST(heard == (Texts{"before 10", "before 3", "struck 3", "struck 10"}), in_order);
    auto const told = play.heard(3, Opcode::SMSG_SPELLNONMELEEDAMAGELOG);
    BOOST_TEST_REQUIRE(told.size() == 2U);
    BOOST_TEST(client::read_spell_damage(told[0]).value().spell == id::fireball);
    // The first one may be enough: the blow itself does not come.
    m.set(play.entity(2), Field::UNIT_FIELD_HEALTH, 3, {});
    BOOST_TEST(!blow(10).landed);
    play.turn();
    BOOST_TEST(play.is_over());
    // One that strikes before each blow, those it strikes too: cut.
    play.fight();
    m.set(play.entity(2), Field::UNIT_FIELD_HEALTH, 1000, {});
    subjects.strikes([](MapCopy& on, Blow const& it) { strike(on, {.by = it.by, .on = it.on, .hit = {.by_a_proc = true, .damage = 1}}); });
    BOOST_TEST(blow(1).landed);
}

// What it costs when nobody listens: said, not judged.
BOOST_AUTO_TEST_CASE(what_it_costs)
{
    Listening play;
    auto& m = play.map(1);
    auto const who = m.ref(play.entity(1));
    constexpr int times = 2'000'000;
    auto const measure = [&](char const* what, int count, auto const& f) {
        auto const from = std::chrono::steady_clock::now();
        for (int i = 0; i < count; ++i)
            f();
        auto const ns = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - from).count();
        std::cout << std::format("{:<40} {:8.1f} ns\n", what, ns / count);
    };
    measure("happened(), nobody listens", times, [&] { happened(m, Died{.who = who}); });
    int heard = 0;
    auto const other = listen<LivesAgain>(m, [&](MapCopy&, LivesAgain const&) { ++heard; });
    measure("the same, somebody listens to another", times, [&] { happened(m, Died{.who = who}); });
    auto const its = listen<Died>(m, [&](MapCopy&, Died const&) { ++heard; });
    constexpr int few = 200'000;
    measure("told to one", few, [&] {
        happened(m, Died{.who = who});
        tell_happenings(m.shared());
    });
    BOOST_TEST(heard == few);
}

BOOST_AUTO_TEST_SUITE_END()
