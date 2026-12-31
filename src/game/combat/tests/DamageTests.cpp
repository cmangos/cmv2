// SPDX-License-Identifier: MIT
// The damage: each step by itself against what official strikes show, then a whole strike and a whole spell as the clients were told them.
#include "game/combat/Damage.h"

#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <random>

using namespace cm::combat;

namespace
{

auto const close_enough = boost::test_tools::tolerance(1e-9);

Striker player(std::int32_t level)
{
    return {.level = level, .skill = level * 5, .of_a_player = true};
}
Target creature(std::int32_t level)
{
    return {.level = level, .defense = level * 5};
}

} // namespace

BOOST_AUTO_TEST_SUITE(damage)

BOOST_AUTO_TEST_CASE(armor)
{
    BOOST_TEST(armor_share(Expansion::classic, 5500, 60) == 0.5, close_enough);
    BOOST_TEST(armor_share(Expansion::tbc, 5500, 60) == 5500 / (5500 + 400 + (85 * 64.5)), close_enough);
    BOOST_TEST(armor_share(Expansion::wotlk, 4000, 59) == 4000 / (4000.0 + 400 + (85 * 59)), close_enough);
    BOOST_TEST(armor_share(Expansion::wotlk, 1e9, 80) == 0.75);
    BOOST_TEST(armor_share(Expansion::wotlk, 0, 80) == 0.0);
    BOOST_TEST(armor_share(Expansion::wotlk, -100, 80) == 0.0);
    // What official creatures let through, strikes of players of level 80 and 70: 0.613 and 0.614 with 9,729; 0.612 with 6,708.
    BOOST_TEST(1 - armor_share(Expansion::wotlk, 9729, 80) == 0.613, boost::test_tools::tolerance(0.006));
    BOOST_TEST(1 - armor_share(Expansion::wotlk, 6708, 70) == 0.612, boost::test_tools::tolerance(0.006));
    // A creature of level 80 on one that changed its armour from 2,332 to 5,062, level 18: its strikes went to 0.614 of what they were.
    BOOST_TEST((1 - armor_share(Expansion::wotlk, 5062, 18)) / (1 - armor_share(Expansion::wotlk, 2332, 18)) == 0.614, boost::test_tools::tolerance(0.01));
}

BOOST_AUTO_TEST_CASE(armor_left_out)
{
    BOOST_TEST(armor_left(5000, 1200, 0, 70) == 3800.0);
    BOOST_TEST(armor_left(1000, 1200, 0, 70) == 0.0);
    // 3.3.5a, a boss of level 83: the part of its 10,643 that can be left out is (10,643 + 16,635) / 3.
    BOOST_TEST(armor_left(10643, 0, 100, 83) == 10643 - ((10643 + 400 + (85 * (83 + (4.5 * 24)))) / 3), close_enough);
    BOOST_TEST(armor_left(10643, 0, 250, 83) == armor_left(10643, 0, 100, 83));
    BOOST_TEST(armor_left(900, 0, 100, 83) == 0.0); // less than that part: all of it
    BOOST_TEST(armor_left(900, 0, 50, 83) == 450.0);
}

BOOST_AUTO_TEST_CASE(glancing)
{
    // What official ones keep on average, by the levels between: 0.945, 0.94, 0.85, 0.75, 0.55, 0.36, 0.18.
    constexpr std::array seen{0.945, 0.94, 0.85, 0.75, 0.55, 0.36, 0.18};
    for (auto const version : {Expansion::tbc, Expansion::wotlk})
        for (std::size_t i = 0; i < seen.size(); ++i)
        {
            auto const kept = glancing_kept(version, static_cast<std::int32_t>(i) * 5, false);
            BOOST_TEST(std::abs(((kept.least + kept.most) / 2) - seen[i]) < 0.03);
        }
    auto const boss = glancing_kept(Expansion::wotlk, 15, false);
    BOOST_TEST(boss.least == 0.65, close_enough);
    BOOST_TEST(boss.most == 0.85, close_enough);
    auto const old = glancing_kept(Expansion::classic, 15, false);
    BOOST_TEST(old.least == 0.55, close_enough);
    BOOST_TEST(old.most == 0.75, close_enough);
    auto const mage = glancing_kept(Expansion::classic, 15, true);
    BOOST_TEST(mage.least == 0.01, close_enough);
    BOOST_TEST(mage.most == 0.45, close_enough);
    for (std::int32_t points = -50; points < 500; ++points)
        for (auto const version : {Expansion::classic, Expansion::wotlk})
            for (bool const caster : {false, true})
            {
                auto const kept = glancing_kept(version, points, caster);
                BOOST_REQUIRE(kept.least > 0 && kept.least <= kept.most && kept.most <= 1);
            }
    // 1.12.1: skill beyond its level softens it. Not since.
    Striker trained = player(60);
    trained.skill = 310;
    BOOST_TEST(glancing_points(Expansion::classic, trained, creature(63)) == 5);
    BOOST_TEST(glancing_points(Expansion::tbc, trained, creature(63)) == 15);
}

BOOST_AUTO_TEST_CASE(critical_strikes_and_resilience)
{
    BOOST_TEST(critical_factor(false, 0, 0) == 2.0);
    BOOST_TEST(critical_factor(true, 0, 0) == 1.5);
    BOOST_TEST(critical_factor(true, 0, 100) == 2.0);
    BOOST_TEST(critical_factor(false, 3, 20) == 1 + (1.06 * 1.2), close_enough);
    BOOST_TEST(critical_factor(true, -90, 0) == 1.0);
    auto const old = resilience(Expansion::tbc, 10);
    BOOST_TEST(old.critical_chance == 10.0);
    BOOST_TEST(old.critical_factor == 0.8, close_enough);
    BOOST_TEST(old.tick_factor == 0.9, close_enough);
    BOOST_TEST(old.factor == 1.0);
    BOOST_TEST(resilience(Expansion::tbc, 20).critical_factor == 0.75, close_enough);
    auto const newer = resilience(Expansion::wotlk, 10);
    BOOST_TEST(newer.critical_factor == 0.78, close_enough);
    BOOST_TEST(newer.factor == 0.8, close_enough);
    BOOST_TEST(newer.tick_factor == 1.0);
    BOOST_TEST(resilience(Expansion::wotlk, 20).critical_factor == 0.67, close_enough);
    BOOST_TEST(resilience(Expansion::classic, 10).critical_chance == 0.0);
}

BOOST_AUTO_TEST_CASE(shields_of_magic)
{
    std::array shields{Shield{.schools = 0x7F, .left = 100, .mana = 2}, Shield{.schools = 4, .left = 500}, Shield{.schools = 0x7F, .left = 30},
        Shield{.schools = 0x7F, .left = 0}};
    // Physical: not the one against fire; the free one first, then the one that costs, as far as the mana goes.
    BOOST_TEST((absorb(shields, physical, 90, 40) == Absorbed{.damage = 50, .mana = 40}));
    BOOST_TEST(shields[0].left == 80);
    BOOST_TEST(shields[1].left == 500);
    BOOST_TEST(shields[2].left == 0);
    BOOST_TEST((absorb(shields, 4, 90, 40) == Absorbed{.damage = 90, .mana = 0}));
    BOOST_TEST(shields[1].left == 410);
    BOOST_TEST((absorb(shields, physical, 1000, 1000) == Absorbed{.damage = 80, .mana = 160}));
    BOOST_TEST((absorb({}, physical, 10, 10) == Absorbed{}));
}

BOOST_AUTO_TEST_CASE(a_strike)
{
    std::array const part{Part{.damage = 1000}};
    Defenses defenses{.armor = 9729, .block_value = 200, .health = 500};
    auto const through = 1000 * (1 - armor_share(Expansion::wotlk, 9729, 80));
    auto const strike = [&](Outcome outcome) {
        return strike_damage(Expansion::wotlk, outcome, part, player(80), creature(80), defenses, critical_factor(false, 0, 0), {});
    };
    auto const plain = strike(Outcome::plain);
    BOOST_TEST(plain.total == static_cast<std::uint32_t>(through));
    BOOST_TEST(plain.overkill == plain.total - 500);
    BOOST_TEST(plain.for_rage == plain.total);
    BOOST_TEST(plain.raw == 1000.0, close_enough);
    BOOST_TEST(strike(Outcome::critical).total == static_cast<std::uint32_t>(through * 2));
    BOOST_TEST(strike(Outcome::crushing).total == static_cast<std::uint32_t>(through * 1.5));
    BOOST_TEST(strike(Outcome::glancing).total == static_cast<std::uint32_t>(through * 0.95));
    auto const blocked = strike(Outcome::blocked);
    BOOST_TEST(blocked.total == plain.total - 200);
    BOOST_TEST(blocked.blocked == 200U);
    BOOST_TEST(blocked.for_rage == plain.for_rage);
    BOOST_TEST(blocked.overkill == 0U);
    defenses.block_value = 5000;
    auto const whole = strike(Outcome::blocked);
    BOOST_TEST(whole.total == 0U);
    BOOST_TEST(whole.blocked == plain.total);
    // Parried: no damage, the rage of the strike it would have been. Missed: none.
    auto const parried = strike(Outcome::parried);
    BOOST_TEST(parried.total == 0U);
    BOOST_TEST(parried.parts.at(0).damage == 0U);
    BOOST_TEST(parried.for_rage == plain.for_rage);
    BOOST_TEST(parried.raw == 0.0);
    BOOST_TEST(strike(Outcome::missed).for_rage == 0.0);
    // The client is told the line with what is absorbed, and the total without.
    std::array shield{Shield{.schools = 0x7F, .left = 74}};
    defenses.shields = shield;
    auto const absorbed = strike(Outcome::plain);
    BOOST_TEST((absorbed.parts.at(0) == DamagePart{.damage = plain.total, .absorbed = 74}));
    BOOST_TEST(absorbed.total == plain.total - 74);
    BOOST_TEST(absorbed.for_rage == plain.for_rage);
}

BOOST_AUTO_TEST_CASE(a_strike_that_burns)
{
    // The fire is not stopped by the armour; the shield in hand stops the first part first.
    std::array const parts{Part{.damage = 100}, Part{.schools = 4, .damage = 50, .resisted = 0.1}};
    Defenses const defenses{.armor = 1e9, .block_value = 30, .health = 10000};
    auto const found = strike_damage(Expansion::wotlk, Outcome::blocked, parts, {.level = 80, .skill = 400}, {.level = 80, .defense = 400}, defenses, 2, {});
    BOOST_TEST(found.blocked == 30U);
    BOOST_TEST((found.parts.at(0) == DamagePart{}));
    BOOST_TEST((found.parts.at(1) == DamagePart{.schools = 4, .damage = 40, .resisted = 5})); // 50 - 5, a tenth of 45 to the nearest
    BOOST_TEST(found.total == 40U);
    // Armour lets one point through.
    std::array const small{Part{.damage = 2}};
    BOOST_TEST(strike_damage(Expansion::classic, Outcome::plain, small, player(1), creature(60), defenses, 2, {}).total == 1U);
    // Weak to it: more, and told below 0.
    std::array const weak{Part{.schools = 4, .damage = 100, .resisted = -0.25}};
    auto const more = strike_damage(Expansion::classic, Outcome::plain, weak, player(1), creature(60), defenses, 2, {});
    BOOST_TEST((more.parts.at(0) == DamagePart{.schools = 4, .damage = 125, .resisted = -25}));
    BOOST_TEST(more.total == 125U);
    // Resilience, against a player.
    Defenses arena{.resilience = resilience(Expansion::wotlk, 10), .health = 10000};
    std::array const hundred{Part{.damage = 1000}};
    BOOST_TEST(strike_damage(Expansion::wotlk, Outcome::critical, hundred, player(80), {}, arena, 2, {}).total == 1248U); // x 2 x 0.78 x 0.8
    BOOST_TEST(strike_damage(Expansion::wotlk, Outcome::plain, hundred, {.level = 80}, {}, arena, 2, {}).total == 1000U); // of a creature
}

BOOST_AUTO_TEST_CASE(official_spell)
{
    // 3.3.5a: 4,125 of damage, 415 resisted, critical. A tenth of 4,150 is resisted first; what is left is made critical after.
    auto const found = spell_damage(Expansion::wotlk, {.schools = 0x40, .amount = 4150, .resisted = 0.1, .critical = 4125.5 / 3735, .by_a_player = true}, {.health = 100000});
    BOOST_TEST(found.parts.at(0).resisted == 415);
    BOOST_TEST(found.total == 4125U);
}

BOOST_AUTO_TEST_CASE(a_spell)
{
    Defenses defenses{.armor = 9729, .taken = 1.13, .health = 1000000};
    auto const cursed = spell_damage(Expansion::wotlk, {.schools = 4, .amount = 1000, .resisted = 0.2, .critical = 1.5}, defenses);
    BOOST_TEST(cursed.parts.at(0).resisted == 200);
    BOOST_TEST(cursed.total == 1356U); // 800 x 1.13 x 1.5
    // One of a weapon: armour, no resistance; a tick of it: neither.
    auto const through = 1000 * (1 - armor_share(Expansion::wotlk, 9729, 80)) * 1.13;
    BOOST_TEST(spell_damage(Expansion::wotlk, {.amount = 1000, .resisted = 0.5, .caster_level = 80}, defenses).total == static_cast<std::uint32_t>(through));
    BOOST_TEST(spell_damage(Expansion::wotlk, {.amount = 1000, .tick = true, .caster_level = 80}, defenses).total == 1130U);
    defenses.block_value = 100;
    auto const blocked = spell_damage(Expansion::wotlk, {.amount = 1000, .blocked = true, .caster_level = 80}, defenses);
    BOOST_TEST(blocked.blocked == 100U);
    BOOST_TEST(blocked.total == static_cast<std::uint32_t>(through) - 100);
    // Resilience on a tick, 2.4.3.
    BOOST_TEST(spell_damage(Expansion::wotlk, {.schools = 32, .amount = 1000, .tick = true}, {.resilience = resilience(Expansion::tbc, 10)}).total == 900U);
    BOOST_TEST(spell_damage(Expansion::wotlk, {.schools = 32, .amount = -5}, {}).total == 0U);
}

BOOST_AUTO_TEST_CASE(the_power_of_spells)
{
    cm::gamedata::Spell spell;
    spell.defense_type = 1;
    spell.effect_bonus_coefficient = {0.857F, 0, 0};
    BOOST_TEST(power_share(Expansion::wotlk, spell, 0).value() == 0.857, boost::test_tools::tolerance(1e-6));
    BOOST_TEST(!power_share(Expansion::wotlk, spell, 3).has_value());
    BOOST_TEST(!power_share(Expansion::tbc, spell, 0).has_value());
    spell.defense_type = 2;
    BOOST_TEST(!power_share(Expansion::wotlk, spell, 0).has_value());
    BOOST_TEST(usual_power_share(3500, false) == 1.0);
    BOOST_TEST(usual_power_share(0, false) == 1500 / 3500.0, close_enough);
    BOOST_TEST(usual_power_share(10000, true) == 1.0);
    BOOST_TEST(usual_tick_share(15000, 3000) == 0.2, close_enough);
    BOOST_TEST(usual_tick_share(15000, 0) == 0.0);

    spell.spell_level = 10;
    spell.max_level = 14;
    BOOST_TEST(low_rank_kept(Expansion::classic, spell, 60, false) == 0.625, close_enough);
    BOOST_TEST(low_rank_kept(Expansion::tbc, spell, 70, false) == 0.625 * 20 / 70, close_enough);
    BOOST_TEST(low_rank_kept(Expansion::wotlk, spell, 26, true) == 0.5, close_enough);
    BOOST_TEST(low_rank_kept(Expansion::wotlk, spell, 80, true) == 0.0);
    BOOST_TEST(low_rank_kept(Expansion::tbc, spell, 10, true) == 1.0);
    spell.spell_level = 0;
    BOOST_TEST(low_rank_kept(Expansion::tbc, spell, 70, false) == 1.0);
}

BOOST_AUTO_TEST_CASE(whatever_the_numbers)
{
    std::mt19937 random{20261230};
    std::uniform_real_distribution<double> number{-1e10, 1e10};
    std::uniform_real_distribution<double> small{-2, 2};
    std::uniform_int_distribution<std::int32_t> level{-10, 200};
    std::uniform_int_distribution<int> outcome{0, 7};
    for (int i = 0; i < 5000; ++i)
    {
        std::array shields{Shield{.schools = 0x7F, .left = level(random), .mana = static_cast<float>(small(random))}};
        Defenses const defenses{.armor = number(random), .block_value = static_cast<std::uint32_t>(level(random)), .taken = small(random), .shields = shields,
            .mana = 50, .health = 100};
        std::array const parts{Part{.damage = number(random), .resisted = small(random)}, Part{.schools = 4, .damage = number(random), .resisted = small(random)}};
        auto const strike = strike_damage(Expansion::wotlk, static_cast<Outcome>(outcome(random)), parts, player(level(random)), creature(level(random)),
            defenses, small(random), {small(random)});
        std::uint64_t told = 0;
        for (auto const& part : strike.parts)
        {
            BOOST_REQUIRE(part.absorbed <= part.damage);
            told += part.damage - part.absorbed;
        }
        BOOST_REQUIRE(strike.total == std::min<std::uint64_t>(told, std::numeric_limits<std::uint32_t>::max()));
        BOOST_REQUIRE(strike.overkill <= strike.total);
    }
}

BOOST_AUTO_TEST_CASE(a_normal_speed)
{
    auto const of = [](unsigned subclass) { return normal_seconds(1U << subclass); };
    BOOST_TEST(normal_seconds(0) == 2.4); // bare hands
    for (unsigned const one_hand : {0U, 4U, 7U, 13U})
        BOOST_TEST(of(one_hand) == 2.4);
    for (unsigned const two_hands : {1U, 5U, 6U, 8U, 10U})
        BOOST_TEST(of(two_hands) == 3.3);
    BOOST_TEST(of(15) == 1.7);
    for (unsigned const from_afar : {2U, 3U, 16U, 18U})
        BOOST_TEST(of(from_afar) == 2.8);
}

BOOST_AUTO_TEST_SUITE_END()
