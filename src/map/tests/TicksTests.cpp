// SPDX-License-Identifier: MIT
// What auras do every few seconds, in a duel: how many times, how much, when the spell is cast again, when someone leaves.
#include "map/tests/FightPlay.h"

#include "game/client/packets/Dispels.h"
#include "game/client/packets/Vitals.h"
#include "game/combat/Magic.h"
#include "map/world/Happenings.h"
#include "map/world/Ticks.h"

#include <cstdlib>
#include <iostream>

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;

namespace cm::map::test
{

class Afflicted : public Fight
{
public:
    explicit Afflicted(Expansion given) : Fight(given, 60)
    {
        for (Guid const one : {1, 2})
            for (auto const spell : {id::pain, id::immolate, id::venom, id::withers, id::at_once, id::drain_life, id::agony, id::bleeds, id::shadow_shield, id::no_shadow, id::renew, id::fireball})
                give(one, spell);
    }
    void give(Guid who, std::uint32_t spell) { world::learn(map(who), entity(who), spell); }
    // It is there from the next turn on.
    void afflict(std::uint32_t spell, Guid by = 1, Guid on = 2)
    {
        cast(by, spell, on);
        BOOST_TEST_REQUIRE(refused(by) == -1);
        turn();
    }
    [[nodiscard]] std::vector<client::DamageTick> ticks(Guid who = 3) const
    {
        std::vector<client::DamageTick> out;
        for (auto const& body : heard(who, Opcode::SMSG_PERIODICAURALOG))
            if (auto const one = client::read_periodic_damage_log(body))
                out.push_back(*one);
        return out;
    }
    [[nodiscard]] std::uint32_t lost(Guid who = 3) const
    {
        std::uint32_t all = 0;
        for (auto const& one : ticks(who))
            all += one.damage.damage;
        return all;
    }
    [[nodiscard]] world::Aura const* aura(std::uint32_t spell, Guid who = 2)
    {
        auto const& all = map(who).registry().get<world::Auras>(entity(who)).all;
        auto const at = std::ranges::find(all, spell, &world::Aura::spell);
        return at == all.end() ? nullptr : &*at;
    }
    [[nodiscard]] std::size_t wakes(Guid who = 2) { return map(who).registry().get<world::Auras>(entity(who)).wakes.size(); }
    // One tick of 10, with these rolls.
    client::SpellDamage one_tick(std::vector<float> rolls = {})
    {
        afflict(id::pain);
        told.clear();
        dice(1, std::move(rolls));
        wait(3s);
        auto const all = ticks();
        BOOST_TEST_REQUIRE(all.size() == 1U);
        return all[0].damage;
    }
};

} // namespace cm::map::test

BOOST_AUTO_TEST_SUITE(ticks)

BOOST_DATA_TEST_CASE(five_in_fifteen_seconds, each_version, version)
{
    Afflicted play{version};
    play.afflict(id::pain);
    play.wait(2900ms);
    BOOST_TEST(play.ticks().empty());
    play.turn();
    BOOST_TEST_REQUIRE(play.ticks().size() == 1U); // after a whole interval
    auto const [damage, kind] = play.ticks()[0];
    BOOST_TEST((damage == client::SpellDamage{.target = 2, .caster = 1, .spell = id::pain, .damage = 10, .schools = 32, .tick = true}));
    BOOST_TEST(kind == 3U);
    BOOST_TEST(play.health(2) == 990U);
    BOOST_TEST(play.ticks(1).size() == 1U);
    BOOST_TEST(play.ticks(2).size() == 1U);
    BOOST_TEST(play.damages(3).empty());
    play.wait(11'900ms);
    BOOST_TEST(play.ticks().size() == 4U);
    BOOST_TEST_REQUIRE(play.aura(id::pain) != nullptr);
    BOOST_TEST(play.aura(id::pain)->harmful);
    play.turn(); // the last one, then its end
    BOOST_TEST(play.lost() == 50U);
    BOOST_TEST(play.aura(id::pain) == nullptr);
    play.wait(10s);
    BOOST_TEST(play.ticks().size() == 5U);
    BOOST_TEST(play.wakes() == 0U);
}

BOOST_DATA_TEST_CASE(it_burns_after_the_blow, each_version, version)
{
    Afflicted play{version};
    play.afflict(id::immolate);
    BOOST_TEST(play.damages(3).at(0).damage == 8U);
    play.wait(15s);
    BOOST_TEST(play.ticks().size() == 5U);
    BOOST_TEST(play.lost() == 20U);
}

BOOST_DATA_TEST_CASE(a_part_of_its_health, each_version, version)
{
    Afflicted play{version};
    play.give(1, id::shadow_power); // for nothing here
    play.afflict(id::withers);
    play.wait(3s);
    BOOST_TEST_REQUIRE(play.ticks().size() == 1U);
    BOOST_TEST(play.ticks()[0].aura == 89U);
    BOOST_TEST(play.ticks()[0].damage.damage == play.field(2, Field::UNIT_FIELD_MAXHEALTH) / 20);
}

BOOST_DATA_TEST_CASE(one_that_begins_when_it_is_put, each_version, version)
{
    Afflicted play{version};
    play.afflict(id::at_once);
    play.turn();
    BOOST_TEST(play.ticks().size() == (version == Expansion::classic ? 0U : 1U)); // 1.12.1 has no such word
    play.wait(15s);
    BOOST_TEST(play.ticks().size() == (version == Expansion::classic ? 5U : 6U));
}

// The power of who cast it is that of then; what its target makes of it, that of now.
BOOST_DATA_TEST_CASE(what_is_settled_and_what_is_not, each_version, version)
{
    Afflicted play{version};
    auto own = std::make_shared<rules::Game>(rules::original_game(version));
    own->powers.set(id::pain, 0, {.spell = 0.2});
    play.world->set_game(own);
    play.give(1, id::shadow_power);
    play.turn();
    play.afflict(id::pain);
    play.wait(3s);
    BOOST_TEST(play.lost() == 30U);
    world::unlearn(play.map(1), play.entity(1), id::shadow_power);
    play.wait(3s);
    BOOST_TEST(play.lost() == 60U);
    play.cast(2, id::shadow_shield);
    play.told.clear();
    play.wait(3s);
    BOOST_TEST_REQUIRE(play.ticks().size() == 1U);
    BOOST_TEST(play.ticks()[0].damage.absorbed == 12U);
    BOOST_TEST(play.ticks()[0].damage.damage == 18U);
    // Cast again, it is worth what it is worth now.
    play.afflict(id::pain);
    play.told.clear();
    play.wait(3s);
    BOOST_TEST(play.lost() == 10U);
}

BOOST_DATA_TEST_CASE(resisted_in_part, each_version, version)
{
    Afflicted play{version};
    play.give(2, id::resists_shadow);
    auto const told = play.one_tick({0.6F});
    auto const share = combat::resisted_share(version, combat::average_resisted(version, 60, 0, {.level = 60, .resistance = 150, .of_a_player = true}), static_cast<double>(0.6F));
    BOOST_TEST(told.resisted == std::lround(10 * share));
    BOOST_TEST(told.resisted > 0);
    BOOST_TEST(told.damage + static_cast<std::uint32_t>(told.resisted) == 10U);
    // Each has a roll of its own.
    play.told.clear();
    play.dice(1, {0.0F});
    play.wait(3s);
    BOOST_TEST(play.ticks().at(0).damage.resisted < told.resisted);
}

BOOST_DATA_TEST_CASE(critical_by_an_aura_in_3_3_5a, each_version, version)
{
    bool const wotlk = version == Expansion::wotlk;
    Afflicted play{version};
    play.give(1, id::lucky);
    BOOST_TEST(play.one_tick({0.0F, 0.0F}).flags == 0U); // whatever its chances
    play.give(1, id::critical_pains);
    play.told.clear();
    play.dice(1, {0.1F, 0.99F});
    play.wait(3s);
    auto const told = play.ticks().at(0).damage;
    BOOST_TEST(told.flags == (wotlk ? client::spell_damage_flag::critical : 0U));
    BOOST_TEST(told.damage == (wotlk ? 15U : 10U));
    // Not those of another spell.
    play.afflict(id::venom);
    play.told.clear();
    play.dice(1, std::vector<float>(8, 0.1F));
    play.wait(3s);
    for (auto const& one : play.ticks())
        if (one.damage.spell == id::venom)
            BOOST_TEST(one.damage.flags == 0U);
    // What heals too: half as much again.
    play.give(2, id::critical_pains);
    play.give(2, id::lucky);
    play.wait(20s);
    play.set_health(2, 500);
    play.cast(2, id::renew, 2);
    play.told.clear();
    play.dice(1, {0.1F});
    play.wait(3s);
    auto const heals = play.heard(1, Opcode::SMSG_PERIODICAURALOG);
    BOOST_TEST_REQUIRE(heals.size() == 1U);
    client::Gain const gain{.target = 2, .caster = 2, .spell = id::renew, .amount = wotlk ? 13U : 9U};
    BOOST_TEST((heals[0] == client::write_periodic_heal_log(gain, 8, wotlk)));
    // Twice as much, on another server.
    rules::Rules other;
    BOOST_TEST(other.set(rules::Rule::combat_critical_heal, 2));
    play.world->set_rules(other);
    play.told.clear();
    play.dice(1, {0.1F});
    play.wait(3s);
    auto const more = play.heard(1, Opcode::SMSG_PERIODICAURALOG);
    BOOST_TEST_REQUIRE(more.size() == 1U);
    client::Gain const doubled{.target = 2, .caster = 2, .spell = id::renew, .amount = wotlk ? 18U : 9U};
    BOOST_TEST((more[0] == client::write_periodic_heal_log(doubled, 8, wotlk)));
}

BOOST_DATA_TEST_CASE(cast_again_its_clock_begins_again, each_version, version)
{
    Afflicted play{version};
    play.afflict(id::pain);
    play.wait(5s); // one tick, and two thirds of the next
    BOOST_TEST(play.ticks().size() == 1U);
    play.afflict(id::pain);
    play.wait(2900ms);
    BOOST_TEST(play.ticks().size() == 1U); // that one is lost
    play.turn();
    BOOST_TEST(play.ticks().size() == 2U);
    play.wait(12s);
    BOOST_TEST(play.ticks().size() == 6U); // whole again, never added
    BOOST_TEST(play.aura(id::pain) == nullptr);
    // One that heals, the same.
    play.told.clear();
    play.cast(2, id::renew, 2);
    play.wait(2s);
    play.cast(2, id::renew, 2);
    play.wait(2900ms);
    BOOST_TEST(play.heard(3, Opcode::SMSG_PERIODICAURALOG).empty());
    play.turn();
    BOOST_TEST(play.heard(3, Opcode::SMSG_PERIODICAURALOG).size() == 1U);
}

BOOST_DATA_TEST_CASE(one_more_keeps_the_pace, each_version, version)
{
    Afflicted play{version};
    play.afflict(id::venom);
    std::vector<std::uint32_t> all;
    for (int i = 0; i < 4; ++i)
    {
        play.wait(1900ms);
        play.afflict(id::venom); // 2, 4, 6, 8 s after the first
    }
    play.wait(1s); // 9 s
    for (auto const& one : play.ticks())
        all.push_back(one.damage.damage);
    BOOST_TEST(all == (std::vector<std::uint32_t>{10, 15, 15}), boost::test_tools::per_element());
    play.wait(13'900ms); // 22.9 s: it ends at 23
    BOOST_TEST(play.ticks().size() == 7U); // 12, 15, 18, 21
    play.turn();
    BOOST_TEST(play.ticks().size() == 7U);
    BOOST_TEST(play.aura(id::venom) == nullptr);
}

// Haste shortens both, and each is rounded: none is lost.
BOOST_DATA_TEST_CASE(as_many_ticks_with_haste, each_version, version)
{
    Afflicted play{version};
    auto& m = play.map(2);
    auto const* const spell = world::spell_of(m, id::pain);
    for (double const haste : {1.1, 1.0333, 1.2718, 1.5, 2.0})
    {
        std::chrono::milliseconds const lasts{std::lrint(18'000 / haste)};
        world::put_aura(m, play.entity(2), {.spell = *spell, .caster = 1, .level = 60, .effects = 1, .harmful = true, .amounts = {1, 0, 0},
                                               .periods = {static_cast<std::uint32_t>(std::lrint(3000 / haste)), 0, 0}, .lasts = lasts});
        play.told.clear();
        play.wait(20s);
        BOOST_TEST(play.ticks().size() == 6U, haste);
    }
}

BOOST_DATA_TEST_CASE(no_fight_and_no_cast_put_back, each_version, version)
{
    Afflicted play{version};
    play.afflict(id::pain);
    BOOST_TEST(play.in_combat(2));
    play.wait(8s);
    BOOST_TEST(play.ticks().size() == 2U);
    BOOST_TEST(!play.in_combat(1));
    BOOST_TEST(!play.in_combat(2));
    play.wait(200ms);
    play.told.clear();
    play.cast(2, id::fireball, 1);
    play.wait(1s); // a tick meanwhile
    BOOST_TEST(play.ticks().size() == 1U);
    BOOST_TEST(play.heard(2, Opcode::SMSG_SPELL_DELAYED).empty());
    play.wait(500ms);
    BOOST_TEST(play.heard(2, Opcode::SMSG_SPELL_GO).size() == 1U);
}

BOOST_DATA_TEST_CASE(a_duel_lost_by_a_tick, each_version, version)
{
    Afflicted play{version};
    play.afflict(id::pain);
    play.afflict(id::venom);
    play.afflict(id::pain, 2, 1);
    play.set_health(2, 8);
    play.told.clear();
    play.wait(3s);
    BOOST_TEST(play.is_over());
    BOOST_TEST(play.health(2) == 1U);
    BOOST_TEST((world::life_of(play.map(2), play.entity(2)) == world::Life::alive));
    BOOST_TEST_REQUIRE(!play.ticks().empty());
    BOOST_TEST(play.ticks()[0].damage.damage == 10U);
    BOOST_TEST(play.ticks()[0].damage.overkill == (version == Expansion::wotlk ? 3U : 0U));
    for (Guid const one : {1, 2})
        for (auto const spell : {id::pain, id::venom})
            BOOST_TEST(play.aura(spell, one) == nullptr);
    auto const count = play.ticks().size();
    play.wait(20s);
    BOOST_TEST(play.ticks().size() == count); // nothing more, on either
}

BOOST_DATA_TEST_CASE(who_leaves_takes_nothing_with_it, each_version, version)
{
    { // who has it goes to another map: it has fled
        Afflicted play{version};
        play.afflict(id::pain);
        play.type(2, ".go 0 0 0 1");
        play.turn();
        play.say(2, Opcode::MSG_MOVE_WORLDPORT_ACK);
        BOOST_TEST(play.map(2).key().map == 1U);
        BOOST_TEST(play.aura(id::pain) == nullptr);
        play.wait(15s);
        BOOST_TEST(play.ticks(2).empty());
    }
    { // who cast it leaves the game
        Afflicted play{version};
        play.afflict(id::pain);
        play.world->remove(1);
        BOOST_TEST(play.aura(id::pain) == nullptr);
        play.wait(15s);
        BOOST_TEST(play.ticks().empty());
    }
    { // who cast it is dead
        Afflicted play{version};
        play.afflict(id::pain);
        play.wait(2900ms);
        play.type(1, ".die");
        play.turn(); // its duel is not over at once
        BOOST_TEST(play.lost() == 10U);
        BOOST_TEST(play.health(2) == 990U);
    }
}

BOOST_DATA_TEST_CASE(stopped_by_an_immunity, each_version, version)
{
    Afflicted play{version};
    play.afflict(id::pain);
    play.wait(3s);
    BOOST_TEST(play.lost() == 10U);
    play.cast(2, id::no_shadow);
    BOOST_TEST_REQUIRE(play.aura(id::no_shadow) != nullptr);
    play.told.clear();
    play.wait(3s);
    BOOST_TEST(play.ticks().empty());
    auto const told = play.heard(3, Opcode::SMSG_SPELLORDAMAGE_IMMUNE);
    BOOST_TEST_REQUIRE(told.size() == 1U);
    BOOST_TEST((client::read_immune(told[0]).value() == client::Immune{.caster = 1, .target = 2, .spell = id::pain, .tick = true}));
    // Once it is over, the rest of them come.
    world::remove_auras_of(play.map(2), play.entity(2), id::no_shadow);
    play.wait(9s);
    BOOST_TEST(play.lost() == 30U);
}

// Kept while it was away: what was put by one who is not there. No duel is left to lose.
BOOST_DATA_TEST_CASE(of_one_who_is_gone, each_version, version)
{
    Afflicted play{version};
    play.give(1, id::critical_pains);
    play.afflict(id::pain);
    play.wait(4s);
    auto kept = play.state(2);
    BOOST_TEST_REQUIRE(kept.rows.character_aura.size() == 1U);
    BOOST_TEST(kept.rows.character_aura[0].caster_guid == 1U);
    play.world->remove(2);
    play.world->remove(1);
    play.told.clear();
    play.enter(kept);
    play.set_health(2, 25);
    play.turn(19);
    BOOST_TEST(play.ticks().empty());
    play.turn(); // two seconds were left
    BOOST_TEST_REQUIRE(play.ticks().size() == 1U);
    BOOST_TEST(play.ticks()[0].damage.caster == 1U);
    BOOST_TEST(play.ticks()[0].damage.damage == 10U);
    play.turn(29);
    play.set_health(2, 5);
    play.turn();
    BOOST_TEST((world::life_of(play.map(2), play.entity(2)) == world::Life::dead));
    BOOST_TEST(play.ticks().size() == 2U);
    play.wait(10s);
    BOOST_TEST(play.ticks().size() == 2U); // not the dead
}

// Its time is no whole number of ticks: those that were left come at their hour, and no other.
BOOST_DATA_TEST_CASE(kept_with_a_rest, each_version, version)
{
    Afflicted play{version};
    auto& m = play.map(2);
    world::put_aura(m, play.entity(2), {.spell = *world::spell_of(m, id::pain), .caster = 1, .level = 60, .effects = 1, .harmful = true, .amounts = {1, 0, 0}, .periods = {3000, 0, 0}, .lasts = 10s});
    play.wait(4s);
    auto const kept = play.state(2);
    play.world->remove(2);
    play.world->remove(1); // still there, it could strike no more: its duel is over
    play.told.clear();
    play.enter(kept);
    play.wait(1900ms);
    BOOST_TEST(play.ticks().empty());
    play.turn();
    BOOST_TEST(play.ticks().size() == 1U);
    play.wait(10s);
    BOOST_TEST(play.ticks().size() == 2U);
}

BOOST_DATA_TEST_CASE(what_drains_heals_who_cast_it, each_version, version)
{
    Afflicted play{version};
    play.set_health(1, 500);
    play.cast(1, id::drain_life, 2);
    BOOST_TEST(play.channel(1) == id::drain_life);
    play.turn();
    play.told.clear();
    play.wait(1s);
    auto const told = play.damages(3);
    BOOST_TEST_REQUIRE(told.size() == 1U);
    BOOST_TEST((told[0] == client::SpellDamage{.target = 2, .caster = 1, .spell = id::drain_life, .damage = 10, .schools = 32, .tick = true}));
    BOOST_TEST(play.heard(3, Opcode::SMSG_SPELLHEALLOG).size() == 1U);
    BOOST_TEST(play.heard(3, Opcode::SMSG_PERIODICAURALOG).empty());
    BOOST_TEST(play.health(2) == 990U);
    BOOST_TEST(play.health(1) == 505U); // half of it
    play.wait(7s);
    BOOST_TEST(play.damages(3).size() == 8U); // the last one too
    for (auto const& heal : play.heard(3, Opcode::SMSG_SPELLHEALLOG))
        BOOST_TEST((heal == client::write_heal_log({.target = 1, .caster = 1, .spell = id::drain_life, .amount = 5}, false)));
    BOOST_TEST(play.heard(3, Opcode::SMSG_SPELLHEALLOG).size() == 8U);
    BOOST_TEST(play.channel(1) == 0U);
    BOOST_TEST(play.aura(id::drain_life) == nullptr);
    // A blow shortens the channel, and what it holds.
    play.cast(1, id::drain_life, 2);
    play.turn(5);
    play.told.clear();
    play.strike(2, 1, play.fire(5));
    play.wait(12s);
    BOOST_TEST(play.damages(3).size() == (version == Expansion::wotlk ? 6U : 7U) + 1U); // and that blow
}

BOOST_DATA_TEST_CASE(not_done_by_halves, each_version, version)
{
    Afflicted play{version};
    for (auto const spell : {id::agony, id::bleeds})
    {
        if (spell == id::bleeds && version == Expansion::classic)
            continue; // the weapon has no part in it then
        play.cast(1, spell, 2);
        BOOST_TEST(play.refused(1) == play.number(spells::CastResult::spell_unavailable));
        play.turn(2);
        BOOST_TEST(play.aura(spell) == nullptr);
    }
}

// However many it has and however often they are cast again.
BOOST_DATA_TEST_CASE(few_deadlines, each_version, version)
{
    Afflicted play{version};
    play.cast(2, id::shadow_shield); // half an hour
    for (int i = 0; i < 200; ++i)
    {
        play.cast(1, id::pain, 2);
        play.cast(2, id::renew, 2);
        play.turn(1 + (i % 40));
        BOOST_TEST(play.wakes() <= 3U);
    }
    BOOST_TEST(play.wakes() >= 1U);
    play.wait(20s);
    BOOST_TEST(play.wakes() == 1U);
}

// What the clocks of 500 players take, said in the output; it is not judged. Each is alone where it is, so that nothing is sent but to itself.
BOOST_AUTO_TEST_CASE(five_hundred_with_sixteen_auras)
{
    if (std::getenv("CM_MEASURE") == nullptr)
    {
        BOOST_TEST_MESSAGE("CM_MEASURE is not set: passed over");
        return;
    }
    Play play{Expansion::wotlk};
    constexpr Guid crowd = 500;
    for (Guid guid = 1; guid <= crowd; ++guid)
        play.enter(guid, priest, {}, 60, home_x + static_cast<float>(guid) * 300);
    play.turn(3);
    auto const measure = [&](std::string_view what) {
        std::vector<double> us;
        for (int i = 0; i < 120; ++i)
        {
            play.told.clear();
            auto const from = std::chrono::steady_clock::now();
            play.turn();
            us.push_back(std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - from).count());
        }
        double all = 0;
        for (auto const one : us)
            all += one;
        std::cout << std::format("{:<40} mean {:8.1f} us a turn, longest {:8.1f}\n", what, all / static_cast<double>(us.size()), std::ranges::max(us));
    };
    measure("500 players, no aura");
    auto& m = play.map(1);
    auto const* const renew = world::spell_of(m, id::renew);
    for (Guid guid = 1; guid <= crowd; ++guid)
    {
        for (std::uint32_t i = 0; i < 8; ++i)
        {
            world::put_aura(m, play.entity(guid), {.spell = *world::spell_of(m, 61'000 + i), .caster = guid, .level = 60, .effects = 1, .amounts = {1, 0, 0}, .lasts = 1800s});
            world::put_aura(m, play.entity(guid), {.spell = *renew, .caster = 1000 + i, .level = 60, .effects = 1, .amounts = {1, 0, 0}, .periods = {3000, 0, 0}, .lasts = 600s});
        }
        world::settle(m, play.entity(guid));
        if (guid % 17 == 0)
            play.turn(); // not all at the same time
    }
    measure("with 16 auras each, 8 of them tick");
}

BOOST_AUTO_TEST_SUITE_END()
