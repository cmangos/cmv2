// SPDX-License-Identifier: MIT
// Spells of magic that harm, cast in a duel: what is settled when they leave, when they arrive, what is told and in which order.
#include "map/tests/FightPlay.h"
#include "map/tests/WallPlay.h"

#include "game/combat/Damage.h"
#include "game/combat/Magic.h"
#include "map/world/Happenings.h"
#include "map/world/Later.h"
#include "map/world/SpellDamage.h"

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;
using client::Miss;

namespace cm::map::test
{

// Both of level 60, without the chance that a difference of levels gives; 10 yards between the two. The third one looks on.
class Magicians : public Fight
{
public:
    explicit Magicians(Expansion given) : Fight(given, 60)
    {
        for (Guid const one : {1, 2})
            for (auto const spell : {id::fireball, id::frostbolt, id::shock, id::barrier, id::mana_barrier, id::stab, id::incinerate, id::together, id::holds, id::on_anyone})
                give(one, spell);
    }
    void give(Guid who, std::uint32_t spell) { world::learn(map(who), entity(who), spell); }
    // Its cast, up to its end.
    void ball(Guid from = 1, Guid on = 2)
    {
        cast(from, id::fireball, on);
        wait(1500ms);
    }
    [[nodiscard]] client::SpellGo go(Guid who = 3) const { return client::read_spell_go(heard(who, Opcode::SMSG_SPELL_GO).at(0)).value(); }
    [[nodiscard]] bool slowed(Guid who, std::uint32_t by) { return world::has_aura(map(who), entity(who), by); }
    [[nodiscard]] std::size_t on_the_way(Guid to) { return world::on_their_way_to(map(to), entity(to)); }
    // What it takes of 20 of fire.
    client::SpellDamage burnt(std::vector<float> rolls = {})
    {
        wait(1500ms); // the global cooldown
        told.clear();
        dice(1, std::move(rolls));
        ball();
        turn();
        auto const all = damages(3);
        BOOST_TEST_REQUIRE(all.size() == 1U);
        return all[0];
    }
};

} // namespace cm::map::test

BOOST_AUTO_TEST_SUITE(damage_of_spells)

BOOST_DATA_TEST_CASE(a_frostbolt_flies, each_version, version)
{
    bool const wotlk = version == Expansion::wotlk;
    Magicians play{version};
    play.cast(1, id::frostbolt, 2); // 10 yards, 28 a second: 357 ms
    BOOST_TEST(play.story(3) == "SPELL_GO");
    BOOST_TEST(play.go().hits == std::vector<std::uint64_t>{2}, boost::test_tools::per_element());
    BOOST_TEST(play.go().misses.empty());
    BOOST_TEST((play.go().head.flags & client::cast_flag::misses) == 0U);
    BOOST_TEST(play.in_combat(1)); // since it left
    BOOST_TEST(play.in_combat(2));
    play.turn(3);
    BOOST_TEST(play.on_the_way(2) == 1U);
    BOOST_TEST(play.health(2) == 1000U);
    BOOST_TEST(!play.slowed(2, id::frostbolt));
    play.turn();
    BOOST_TEST(play.on_the_way(2) == 0U);
    BOOST_TEST(play.health(2) == 980U);
    BOOST_TEST(play.slowed(2, id::frostbolt));
    // What flies puts its auras first.
    for (Guid const one : {1, 2, 3})
        BOOST_TEST(play.story(one) == (wotlk ? "SPELL_GO, AURA_UPDATE, SPELLNONMELEEDAMAGELOG, health 980" : "SPELL_GO, SPELLNONMELEEDAMAGELOG, health 980"));
    auto const told = play.damages(3).at(0);
    BOOST_TEST((told == client::SpellDamage{.target = 2, .caster = 1, .spell = id::frostbolt, .damage = 20, .schools = 16}));
    // 3.3.5a's makes its target harder to heal too.
    play.set_health(2, 500);
    play.cast(2, id::lesser_heal, 2);
    play.wait(1500ms);
    BOOST_TEST(play.health(2) == (wotlk ? 540U : 550U));
}

BOOST_DATA_TEST_CASE(without_a_flight_it_lands_at_the_next_turn, each_version, version)
{
    bool const wotlk = version == Expansion::wotlk;
    Magicians play{version};
    play.cast(1, id::shock, 2);
    BOOST_TEST(play.story(3) == "SPELL_GO");
    BOOST_TEST(play.health(2) == 1000U);
    play.turn();
    BOOST_TEST(play.story(3) == (wotlk ? "SPELL_GO, SPELLNONMELEEDAMAGELOG, AURA_UPDATE, health 980" : "SPELL_GO, SPELLNONMELEEDAMAGELOG, health 980")); // in the order of its effects
    BOOST_TEST(play.slowed(2, id::shock));
    // At the end of a cast, the same.
    play.told.clear();
    play.ball();
    BOOST_TEST(play.story(3) == "SPELL_GO");
    play.turn();
    BOOST_TEST(play.story(3) == "SPELL_GO, SPELLNONMELEEDAMAGELOG, health 960");
}

BOOST_DATA_TEST_CASE(as_far_as_it_is_and_no_least_distance, each_version, version)
{
    Magicians play{version};
    play.move(2, home_x + 2);
    play.turn(2);
    play.told.clear();
    play.cast(1, id::frostbolt, 2); // 71 ms
    play.turn();
    BOOST_TEST(play.health(2) == 980U);
    play.move(2, home_x + 34);
    play.turn(2);
    play.cast(1, id::frostbolt, 2); // 1214 ms
    play.turn(12);
    BOOST_TEST(play.health(2) == 980U);
    play.turn();
    BOOST_TEST(play.health(2) == 960U);
}

BOOST_DATA_TEST_CASE(it_misses, each_version, version)
{
    Magicians play{version};
    std::vector<world::Struck> heard;
    auto const receipt = world::listen<world::Struck>(play.map(1), [&](world::MapCopy&, world::Struck const& it) { heard.push_back(it); });
    play.dice(1, {0.005F});
    // 4 % before what helps its caster to hit.
    play.cast(1, id::frostbolt, 2);
    auto const go = play.go();
    BOOST_TEST(go.hits.empty());
    BOOST_TEST_REQUIRE(go.misses.size() == 1U);
    BOOST_TEST(go.misses[0].target == 2U);
    BOOST_TEST((go.misses[0].why == (version == Expansion::wotlk ? Miss::missed : Miss::resisted)));
    BOOST_TEST((go.head.flags & client::cast_flag::misses) != 0U);
    BOOST_TEST(play.in_combat(1));
    BOOST_TEST(play.in_combat(2));
    BOOST_TEST(heard.empty());
    play.turn(5);
    BOOST_TEST(play.health(2) == 1000U);
    BOOST_TEST(!play.slowed(2, id::frostbolt));
    BOOST_TEST(play.damages(3).empty());
    BOOST_TEST_REQUIRE(heard.size() == 1U); // when it would have arrived
    BOOST_TEST((heard[0].hit.missed == go.misses[0].why));
    BOOST_TEST(int{heard[0].hit.schools} == 16);
    BOOST_TEST(!heard[0].taken.landed);
}

BOOST_DATA_TEST_CASE(missed_it_holds_nobody_and_one_does_nothing_at_all, each_version, version)
{
    Magicians play{version};
    auto const mana = [&] { return play.field(1, Field::UNIT_FIELD_POWER1); };
    play.map(1).set(play.entity(1), Field::UNIT_FIELD_MAXPOWER1, 100, {}); // a warrior has none
    play.dice(1, {0.005F});
    play.cast(1, id::together, 2);
    BOOST_TEST(play.go().hits.empty());
    BOOST_TEST(mana() == 0U);
    play.turn(2);
    play.cast(1, id::together, 2);
    BOOST_TEST(mana() == 25U);
    play.turn(2);
    play.dice(1, {0.005F});
    play.cast(1, id::holds, 2);
    BOOST_TEST(play.channel(1) == 0U);
    BOOST_TEST(!world::is_casting(play.map(1), play.entity(1)));
    play.turn(2);
    BOOST_TEST(!play.slowed(2, id::holds));
    // It lands: held, for as long as its channel. One given up before it lands holds nobody.
    play.cast(1, id::holds, 2);
    BOOST_TEST(play.channel(1) == id::holds);
    play.turn(2);
    BOOST_TEST(play.slowed(2, id::holds));
    BOOST_TEST(world::stop_casting(play.map(1), play.entity(1), spells::CastResult::interrupted));
    BOOST_TEST(!play.slowed(2, id::holds));
    play.cast(1, id::holds, 2);
    BOOST_TEST(world::stop_casting(play.map(1), play.entity(1), spells::CastResult::interrupted));
    play.turn(2);
    BOOST_TEST(!play.slowed(2, id::holds));
}

BOOST_DATA_TEST_CASE(resisted_whole, each_version, version)
{
    Magicians play{version};
    play.give(2, id::resists_frost);
    play.dice(1, {0.1F}); // above what misses
    play.cast(1, id::shock, 2);
    BOOST_TEST_REQUIRE(play.go().misses.size() == 1U);
    BOOST_TEST((play.go().misses[0].why == Miss::resisted));
    play.turn();
    BOOST_TEST(play.health(2) == 1000U);
    BOOST_TEST(!play.slowed(2, id::shock));
    // A talent against what slows is enough too.
    Magicians other{version};
    other.give(2, id::resists_snares);
    other.dice(1, {0.5F});
    other.cast(1, id::shock, 2);
    BOOST_TEST_REQUIRE(other.go().misses.size() == 1U);
    BOOST_TEST((other.go().misses[0].why == Miss::resisted));
}

BOOST_DATA_TEST_CASE(resisted_in_part, each_version, version)
{
    Magicians play{version};
    play.give(2, id::resists_fire);
    // It leaves with three: it lands, how much, not critical; the last one is asked when it arrives.
    auto const told = play.burnt({0.9F, 0.5F, 0.99F, 0.6F});
    auto const average = combat::average_resisted(version, 60, 0, {.level = 60, .resistance = 150, .of_a_player = true});
    auto const share = combat::resisted_share(version, average, static_cast<double>(0.6F));
    BOOST_TEST(share > 0);
    BOOST_TEST(share < 1);
    BOOST_TEST(told.resisted == std::lround(20 * share));
    BOOST_TEST(told.damage + static_cast<std::uint32_t>(told.resisted) == 20U);
    if (version != Expansion::wotlk) // by quarters, nothing is resisted at times; there, so near the half, always some
        BOOST_TEST(play.burnt({0.9F, 0.5F, 0.99F, 0.0F}).resisted == 0);
}

// With something else than damage, before 3.3.5a it is whole or not at all; there, a share is lost all the same.
BOOST_DATA_TEST_CASE(resisted_when_it_does_more_than_harm, each_version, version)
{
    Magicians play{version};
    play.give(2, id::resists_frost);
    play.dice(1, {0.9F, 0.5F, 0.5F, 0.99F, 0.6F});
    play.cast(1, id::shock, 2);
    play.turn();
    BOOST_TEST((play.damages(3).at(0).resisted > 0) == (version == Expansion::wotlk));
    BOOST_TEST(play.slowed(2, id::shock));
}

BOOST_DATA_TEST_CASE(critical, each_version, version)
{
    Magicians play{version};
    play.give(1, id::lucky); // half, and what it has already
    std::vector<world::Struck> heard;
    auto const receipt = world::listen<world::Struck>(play.map(1), [&](world::MapCopy&, world::Struck const& it) { heard.push_back(it); });
    auto const told = play.burnt({0.9F, 0.5F, 0.49F});
    BOOST_TEST(told.damage == 30U);
    BOOST_TEST(told.flags == client::spell_damage_flag::critical);
    BOOST_TEST_REQUIRE(heard.size() == 1U);
    BOOST_TEST(heard[0].hit.critical);
    BOOST_TEST(heard[0].taken.lost == 30U);
    BOOST_TEST(play.burnt({0.9F, 0.5F, 0.99F}).flags == 0U);
}

BOOST_DATA_TEST_CASE(what_its_caster_and_its_target_make_of_it, each_version, version)
{
    {
        Magicians play{version};
        play.give(1, id::burns_more);
        BOOST_TEST(play.burnt().damage == 30U);
        play.give(2, id::takes_less);
        BOOST_TEST(play.burnt().damage == 27U);
    }
    Magicians play{version};
    play.give(1, id::fire_power);
    // 100 of power. 3.3.5a's row says 0.4 of it; before, our table 0.123, for its first rank.
    BOOST_TEST(play.burnt().damage == (version == Expansion::wotlk ? 60U : 32U));
    // A realm may have it otherwise.
    auto own = std::make_shared<rules::Game>(rules::original_game(version));
    own->powers.set(id::fireball, 0, {.spell = 0.25});
    play.world->set_game(own);
    BOOST_TEST(play.burnt().damage == 45U);
}

BOOST_DATA_TEST_CASE(its_shields, each_version, version)
{
    Magicians play{version};
    play.map(2).set(play.entity(2), Field::UNIT_FIELD_POWER1, 100, {});
    play.cast(2, id::mana_barrier);
    play.cast(2, id::barrier);
    play.turn();
    BOOST_TEST_REQUIRE(play.slowed(2, id::barrier));
    BOOST_TEST_REQUIRE(play.slowed(2, id::mana_barrier));
    play.cast(1, id::shock, 2);
    play.told.clear();
    auto const before = play.field(2, Field::UNIT_FIELD_POWER1);
    play.turn();
    // The free one first, whichever came first: 15; the other one 5, for 2 of mana each.
    auto const all = play.damages(3);
    BOOST_TEST_REQUIRE(all.size() == 1U);
    BOOST_TEST(all[0].damage == 0U);
    BOOST_TEST(all[0].absorbed == 20U);
    BOOST_TEST(play.health(2) == 1000U);
    BOOST_TEST(play.field(2, Field::UNIT_FIELD_POWER1) == before - 10);
    BOOST_TEST(!play.slowed(2, id::barrier)); // nothing is left of it
    BOOST_TEST(play.slowed(2, id::mana_barrier));
    play.turn();
    auto const told = play.burnt();
    BOOST_TEST(told.absorbed == 5U);
    BOOST_TEST(told.damage == 15U);
    BOOST_TEST(play.health(2) == 985U);
    BOOST_TEST(!play.slowed(2, id::mana_barrier));
}

BOOST_DATA_TEST_CASE(a_shield_without_mana, each_version, version)
{
    Magicians play{version};
    play.cast(2, id::mana_barrier);
    play.turn();
    play.map(2).set(play.entity(2), Field::UNIT_FIELD_POWER1, 6, {});
    play.cast(1, id::shock, 2);
    play.turn();
    BOOST_TEST(play.damages(3).at(0).absorbed == 3U);
    BOOST_TEST(play.field(2, Field::UNIT_FIELD_POWER1) == 0U);
    BOOST_TEST(play.slowed(2, id::mana_barrier));
}

BOOST_DATA_TEST_CASE(a_duel_won_by_a_spell, each_version, version)
{
    bool const wotlk = version == Expansion::wotlk;
    Magicians play{version};
    play.set_health(2, 15);
    play.turn();
    play.told.clear();
    play.cast(1, id::shock, 2);
    play.turn();
    BOOST_TEST(play.health(2) == 1U);
    BOOST_TEST(play.is_over());
    // Nothing of the rest of the spell: who lost is no longer to be harmed.
    BOOST_TEST(!play.slowed(2, id::shock));
    BOOST_TEST(play.story(3) == (wotlk ? "SPELL_GO, AURA_UPDATE, SPELL_GO, SPELLNONMELEEDAMAGELOG, GAMEOBJECT_DESPAWN_ANIM, DUEL_WINNER, health 1"
                                       : "SPELL_GO, SPELL_GO, SPELLNONMELEEDAMAGELOG, GAMEOBJECT_DESPAWN_ANIM, DUEL_WINNER, health 1"));
    auto const told = play.damages(1).at(0);
    BOOST_TEST(told.damage == 20U);
    BOOST_TEST(told.overkill == (wotlk ? 6U : 0U));
    // And it is refused from then on, not lost.
    play.turn();
    play.cast(1, id::shock, 2);
    BOOST_TEST(play.refused(1) == play.number(spells::CastResult::bad_targets));
}

BOOST_DATA_TEST_CASE(two_that_cross, each_version, version)
{
    Magicians play{version};
    play.set_health(1, 5);
    play.set_health(2, 5);
    play.cast(1, id::frostbolt, 2);
    play.turn();
    play.cast(2, id::frostbolt, 1);
    play.turn(8);
    BOOST_TEST(play.health(2) == 1U); // the first that left arrived first
    BOOST_TEST(play.on_the_way(1) == 0U); // and the other one is lost with the duel
    BOOST_TEST(play.damages(3).size() == 1U);
    BOOST_TEST(play.is_over());
}

BOOST_DATA_TEST_CASE(what_happens_while_it_flies, each_version, version)
{
    { // its target goes to another map
        Magicians play{version};
        play.cast(1, id::frostbolt, 2);
        play.type(2, ".go 0 0 0 1");
        play.turn(8);
        BOOST_TEST(play.map(2).key().map == 1U);
        BOOST_TEST(play.health(2) >= 1000U); // out of combat, some comes back
        BOOST_TEST(play.damages(1).empty());
    }
    { // the duel is given up
        Magicians play{version};
        play.cast(1, id::frostbolt, 2);
        play.turn();
        play.answer(2, Opcode::CMSG_DUEL_CANCELLED, play.flag());
        play.turn(8);
        BOOST_TEST(play.is_over());
        BOOST_TEST(play.damages(3).empty());
        BOOST_TEST(!play.slowed(2, id::frostbolt));
    }
    { // who cast it dies: it still arrives, the duel is not over at once
        Magicians play{version};
        play.cast(1, id::frostbolt, 2);
        play.type(1, ".die");
        BOOST_TEST((world::life_of(play.map(1), play.entity(1)) == world::Life::dead));
        play.turn(4);
        BOOST_TEST(play.health(2) == 980U);
    }
    { // who cast it leaves
        Magicians play{version};
        play.cast(1, id::frostbolt, 2);
        play.world->remove(1);
        play.turn(8);
        BOOST_TEST(play.damages(3).empty());
        BOOST_TEST(!play.slowed(2, id::frostbolt));
    }
}

BOOST_DATA_TEST_CASE(a_wall, each_version, version)
{
    Magicians play{version};
    play.cast(1, id::frostbolt, 2);
    play.shared_tables->set_terrain(version, walled(version, 5));
    play.turn(4);
    BOOST_TEST(play.health(2) == 980U); // it had left
    play.cast(1, id::frostbolt, 2);
    BOOST_TEST(play.refused(1) == play.number(spells::CastResult::line_of_sight));
    play.turn(8);
    BOOST_TEST(play.health(2) == 980U);
}

BOOST_DATA_TEST_CASE(not_done_by_halves, each_version, version)
{
    Magicians play{version};
    for (auto const spell : {id::stab, id::incinerate}) // a weapon's; one with a rule that its row does not say
    {
        play.cast(1, spell, 2);
        BOOST_TEST(play.refused(1) == play.number(spells::CastResult::spell_unavailable));
        play.turn(3);
    }
    BOOST_TEST(play.health(2) == 1000U);
    BOOST_TEST(!play.in_combat(2));
    // Nor on who may not be harmed.
    for (auto const spell : {id::shock, id::on_anyone})
    {
        play.told.clear();
        play.cast(1, spell, 3);
        BOOST_TEST(play.refused(1) == play.number(spells::CastResult::bad_targets));
        play.turn(2);
    }
    BOOST_TEST(play.heard(3, Opcode::SMSG_SPELL_GO).empty());
}

// What a tick of an aura will do: the same, told by who has it done.
BOOST_DATA_TEST_CASE(a_tick_goes_through_the_same, each_version, version)
{
    Magicians play{version};
    play.give(2, id::takes_less);
    play.cast(2, id::barrier);
    play.turn();
    auto& m = play.map(2);
    auto const* const spell = world::spell_of(m, id::fireball);
    int told = 0;
    for (auto const by : {play.entity(1), entt::entity{entt::null}}) // it may be gone
        world::harm(m, {.spell = *spell, .by = by, .on = play.entity(2), .level = 60, .amount = 20, .tick = true}, [&](world::MapCopy&, world::Hit const& hit, world::Taken const& taken) {
            BOOST_TEST((hit.kind == world::Hit::Kind::tick));
            BOOST_TEST(hit.absorbed == (told == 0 ? 15U : 0U));
            BOOST_TEST(taken.lost == (told == 0 ? 3U : 18U));
            ++told;
        });
    BOOST_TEST(told == 2);
    BOOST_TEST(play.damages(3).empty());
    BOOST_TEST(play.health(2) == 979U);
    BOOST_TEST(!play.in_combat(2));
}

BOOST_AUTO_TEST_SUITE_END()
