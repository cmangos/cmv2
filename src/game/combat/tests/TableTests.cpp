// SPDX-License-Identifier: MIT
// The table of the weapons: the frequencies of official strikes, level by level; its order and its limits; from behind, seated; the three versions.
#include "game/combat/Table.h"

#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <random>

using namespace cm::combat;

namespace
{

Striker creature(std::int32_t level)
{
    return {.level = level, .skill = level * 5, .critical = 5};
}
Target creature_struck(std::int32_t level)
{
    return {.level = level, .defense = level * 5, .dodge = 5, .parry = 5, .block = 5};
}
Striker player(std::int32_t level)
{
    return {.level = level, .skill = level * 5, .critical = 20, .of_a_player = true};
}
Target player_struck(std::int32_t level)
{
    return {.level = level, .defense = level * 5, .dodge = 10, .parry = 8, .block = 12, .of_a_player = true, .player = true};
}

constexpr std::array versions{Expansion::classic, Expansion::tbc, Expansion::wotlk};
constexpr std::array blows{Blow::weapon, Blow::ability, Blow::ranged};

} // namespace

BOOST_AUTO_TEST_SUITE(table_of_strikes)

// Percents seen in 3.x between creatures that no player controls, one weapon in hand, by the levels of the target above the striker, and how far off they may be:
// three times their own uncertainty, 1 at least.
BOOST_AUTO_TEST_CASE(official_frequencies_between_creatures)
{
    struct Seen
    {
        std::int32_t above;
        double count;
        std::array<double, 6> percents; // missed, dodged, parried, blocked, critical, crushing
    };
    constexpr double unsure = -1; // some of the creatures seen there have more critical strikes than 5 %
    constexpr std::array seen{
        Seen{-10, 507, {0.00, 0.00, 0.00, 0.00, 7.10, 84.81}},
        Seen{-5, 5131, {2.51, 2.31, 2.65, 2.61, 6.51, 35.16}},
        Seen{-4, 4724, {2.92, 3.02, 2.73, 2.96, 5.65, 26.25}},
        Seen{-3, 11425, {3.65, 4.42, 3.51, 3.68, 5.43, 0.00}},
        Seen{-2, 30031, {3.97, 4.10, 3.96, 4.01, 5.51, 0.00}},
        Seen{-1, 79182, {4.52, 4.55, 4.58, 4.81, 5.18, 0.00}},
        Seen{0, 174521, {5.05, 5.09, 4.96, 5.59, 5.15, 0.00}},
        Seen{1, 102458, {5.55, 5.49, 5.66, 5.82, 4.14, 0.00}},
        Seen{2, 40750, {5.97, 6.08, 6.11, 5.68, 3.01, 0.00}},
        Seen{3, 15521, {7.58, 6.83, 14.10, 5.93, unsure, 0.00}},
        Seen{4, 4582, {9.17, 6.09, 17.22, 5.75, 1.16, 0.00}},
        Seen{5, 8478, {10.21, 7.46, 20.42, 5.32, 0.00, 0.00}},
        Seen{8, 1412, {11.69, 8.61, 28.30, 6.14, 0.21, 0.00}},
        Seen{10, 1202, {14.56, 11.28, 32.83, 5.66, 0.00, 0.00}},
    };
    constexpr std::array which{Outcome::missed, Outcome::dodged, Outcome::parried, Outcome::blocked, Outcome::critical, Outcome::crushing};
    for (auto const& row : seen)
    {
        auto const found = table(Expansion::wotlk, Blow::weapon, creature(60), creature_struck(60 + row.above));
        for (std::size_t i = 0; i < which.size(); ++i)
        {
            if (row.percents[i] == unsure)
                continue;
            auto const p = found.share(which[i]);
            auto const uncertain = std::max(1.0, 3 * std::sqrt((p + 0.5) * (100 - p) / row.count));
            BOOST_TEST(std::abs(p - row.percents[i]) <= uncertain,
                row.above << " levels above, outcome " << i << ": " << p << ", seen " << row.percents[i]);
        }
    }
}

BOOST_AUTO_TEST_CASE(official_frequencies_of_glancing_strikes)
{
    // Pets of players, in 3.x: none one level under; then 6.8, 12.2, 17.7, 24.1, 49.3, 59.9, 70.5, 78.7 %.
    constexpr std::array expected{0.0, 6.0, 12.0, 18.0, 24.0, 50.0, 60.0, 70.0, 80.0};
    for (std::size_t i = 0; i < expected.size(); ++i)
        for (auto const version : {Expansion::tbc, Expansion::wotlk})
            BOOST_TEST(table(version, Blow::weapon, player(70), creature_struck(69 + static_cast<std::int32_t>(i)))[Outcome::glancing] == expected[i],
                boost::test_tools::tolerance(1e-9));
    auto const old = [](Striker const& s, std::int32_t level) { return table(Expansion::classic, Blow::weapon, s, creature_struck(level))[Outcome::glancing]; };
    BOOST_TEST(old(player(60), 60) == 10.0);
    BOOST_TEST(old(player(60), 63) == 40.0);
    auto mage = player(60);
    mage.spell_caster = true;
    BOOST_TEST(old(mage, 60) == 30.0);
    // More skill than its level has changes nothing; less does.
    auto trained = player(60);
    trained.skill = 315;
    BOOST_TEST(old(trained, 63) == 40.0);
    trained.skill = 290;
    BOOST_TEST(old(trained, 60) == 30.0);
    // Neither on a player, nor from a creature, nor by an ability.
    BOOST_TEST(table(Expansion::wotlk, Blow::weapon, player(80), player_struck(80))[Outcome::glancing] == 0.0);
    BOOST_TEST(table(Expansion::wotlk, Blow::weapon, creature(80), creature_struck(83))[Outcome::glancing] == 0.0);
    BOOST_TEST(table(Expansion::wotlk, Blow::ability, player(80), creature_struck(83))[Outcome::glancing] == 0.0);
}

BOOST_AUTO_TEST_CASE(a_raid_boss)
{
    auto rogue = player(80);
    rogue.two_weapons = true;
    rogue.hit = 8;
    rogue.critical = 30;
    rogue.expertise = 26;
    auto boss = creature_struck(83);
    auto const front = table(Expansion::wotlk, Blow::weapon, rogue, boss);
    BOOST_TEST(front[Outcome::missed] == 19.0, boost::test_tools::tolerance(1e-9));
    BOOST_TEST(front[Outcome::dodged] == 0.0);
    BOOST_TEST(front[Outcome::parried] == 7.5, boost::test_tools::tolerance(1e-9));
    BOOST_TEST(front[Outcome::critical] == 27.0, boost::test_tools::tolerance(1e-9));
    boss.behind = true;
    auto const back = table(Expansion::wotlk, Blow::weapon, rogue, boss);
    BOOST_TEST(back[Outcome::parried] == 0.0);
    BOOST_TEST(back[Outcome::blocked] == 0.0);
    rogue.expertise = 0;
    BOOST_TEST(table(Expansion::wotlk, Blow::weapon, rogue, boss)[Outcome::dodged] == 6.5, boost::test_tools::tolerance(1e-9));
    // An ability: neither the second weapon, nor the end of the table.
    auto const ability = table(Expansion::wotlk, Blow::ability, rogue, boss);
    BOOST_TEST(ability[Outcome::missed] == 0.0);
    BOOST_TEST(ability[Outcome::critical] == 0.0);
    BOOST_TEST(critical_chance(rogue, boss) == 27.0, boost::test_tools::tolerance(1e-9));
    // Before 3.3.5a, 9 % of hit are asked, not 8: the first is worth nothing on a boss.
    rogue.two_weapons = false;
    rogue.hit = 0;
    for (auto const version : versions)
        BOOST_TEST(table(version, Blow::weapon, rogue, boss)[Outcome::missed] == 8.0, boost::test_tools::tolerance(1e-9));
    rogue.hit = 1;
    BOOST_TEST(table(Expansion::tbc, Blow::weapon, rogue, boss)[Outcome::missed] == 8.0, boost::test_tools::tolerance(1e-9));
    rogue.hit = 8;
    BOOST_TEST(table(Expansion::tbc, Blow::weapon, rogue, boss)[Outcome::missed] == 1.0, boost::test_tools::tolerance(1e-9));
    BOOST_TEST(table(Expansion::wotlk, Blow::weapon, rogue, boss)[Outcome::missed] < 1e-6);
}

BOOST_AUTO_TEST_CASE(a_player_struck)
{
    auto const even = table(Expansion::wotlk, Blow::weapon, creature(80), player_struck(80));
    BOOST_TEST(even[Outcome::missed] == 5.0);
    BOOST_TEST(even[Outcome::dodged] == 10.0);
    BOOST_TEST(even[Outcome::parried] == 8.0);
    BOOST_TEST(even[Outcome::blocked] == 12.0);
    BOOST_TEST(even[Outcome::critical] == 5.0);
    BOOST_TEST(even[Outcome::crushing] == 0.0);
    // Three levels above: 0.6 % each way. Crushing blows: 15 points before 3.3.5a, 20 there.
    auto const boss = table(Expansion::wotlk, Blow::weapon, creature(83), player_struck(80));
    BOOST_TEST(boss[Outcome::missed] == 4.4, boost::test_tools::tolerance(1e-9));
    BOOST_TEST(boss[Outcome::dodged] == 9.4, boost::test_tools::tolerance(1e-6));
    BOOST_TEST(boss[Outcome::blocked] == 11.4, boost::test_tools::tolerance(1e-6));
    BOOST_TEST(boss[Outcome::critical] == 5.6, boost::test_tools::tolerance(1e-9));
    BOOST_TEST(boss[Outcome::crushing] == 0.0);
    BOOST_TEST(table(Expansion::tbc, Blow::weapon, creature(83), player_struck(80))[Outcome::crushing] == 15.0);
    BOOST_TEST(table(Expansion::wotlk, Blow::weapon, creature(84), player_struck(80))[Outcome::crushing] == 25.0);
    // The defense beyond its level does nothing to them, but 140 points of it stop every critical strike of a boss.
    auto tank = player_struck(80);
    tank.defense = 540;
    BOOST_TEST(table(Expansion::wotlk, Blow::weapon, creature(84), tank)[Outcome::crushing] == 25.0);
    BOOST_TEST(table(Expansion::wotlk, Blow::weapon, creature(83), tank)[Outcome::critical] < 1e-6);
    tank.defense = 539;
    BOOST_TEST(table(Expansion::wotlk, Blow::weapon, creature(83), tank)[Outcome::critical] > 0.03);
    // 3.3.5a: the points of a rating are worth less and less.
    tank.rated_defense = 139;
    tank.missed_most = 16;
    tank.diminishing = 0.956F;
    BOOST_TEST(table(Expansion::wotlk, Blow::weapon, creature(80), tank)[Outcome::missed] == 5 + (5.56 * 16 / (5.56 + 16 * 0.956)),
        boost::test_tools::tolerance(1e-6));
    BOOST_TEST(table(Expansion::tbc, Blow::weapon, creature(80), tank)[Outcome::missed] == 10.56, boost::test_tools::tolerance(1e-6));
}

BOOST_AUTO_TEST_CASE(where_it_stands_and_what_it_does)
{
    auto target = player_struck(70);
    target.behind = true;
    auto found = table(Expansion::tbc, Blow::weapon, creature(70), target);
    BOOST_TEST(found[Outcome::dodged] + found[Outcome::parried] + found[Outcome::blocked] == 0.0);
    target.behind = false;
    target.helpless = true;
    found = table(Expansion::tbc, Blow::weapon, creature(70), target);
    BOOST_TEST(found[Outcome::dodged] + found[Outcome::parried] + found[Outcome::blocked] == 0.0);
    target.helpless = false;
    target.seated = true;
    target.critical_taken = -50;
    found = table(Expansion::tbc, Blow::weapon, creature(70), target);
    BOOST_TEST(found.share(Outcome::critical) == 95.0);
    BOOST_TEST(block_chance(creature(70), target) == 0.0);
    // A creature dodges what comes from behind.
    auto beast = creature_struck(70);
    beast.behind = true;
    found = table(Expansion::tbc, Blow::weapon, player(70), beast);
    BOOST_TEST(found[Outcome::dodged] == 5.0);
    BOOST_TEST(found[Outcome::parried] == 0.0);
    // What cannot parry does not, whatever the levels.
    beast = creature_struck(73);
    beast.parry = 0;
    BOOST_TEST(table(Expansion::tbc, Blow::weapon, player(70), beast)[Outcome::parried] == 0.0);
    // A shot is neither dodged nor parried.
    found = table(Expansion::tbc, Blow::ranged, player(70), creature_struck(70));
    BOOST_TEST(found[Outcome::dodged] + found[Outcome::parried] == 0.0);
    BOOST_TEST(found[Outcome::missed] == 5.0);
}

BOOST_AUTO_TEST_CASE(one_roll_in_this_order)
{
    Table found;
    found.chances = {10, 10, 10, 10, 10, 10, 10};
    for (int i = 0; i < 100; ++i)
        BOOST_TEST(static_cast<int>(found.at((i + 0.5) / 100)) == std::min(i / 10, 7));
    // Full: the last ones are pushed out.
    found.chances = {30, 40, 20, 24, 50, 50, 50};
    BOOST_TEST(found.share(Outcome::glancing) == 10.0);
    BOOST_TEST(found.share(Outcome::blocked) == 0.0);
    BOOST_TEST(found.share(Outcome::plain) == 0.0);
    BOOST_TEST((found.at(0.9999999) == Outcome::glancing));
    BOOST_TEST((found.at(0) == Outcome::missed));
}

BOOST_AUTO_TEST_CASE(what_was_looked_at)
{
    auto const found = table(Expansion::wotlk, Blow::weapon, player(80), creature_struck(80));
    constexpr std::array expected{0, 1, 3, 3, 7, 7, 7, 7}; // as in every official strike
    for (std::size_t i = 0; i < expected.size(); ++i)
        BOOST_TEST(static_cast<int>(found.looked_at(static_cast<Outcome>(i))) == expected[i]);
    auto beast = creature_struck(80);
    beast.behind = true;
    BOOST_TEST(static_cast<int>(table(Expansion::wotlk, Blow::weapon, player(80), beast).looked_at(Outcome::plain)) == 1);
}

BOOST_AUTO_TEST_CASE(whatever_the_numbers)
{
    std::mt19937 random{20261230};
    std::uniform_int_distribution<std::int32_t> level{-5, 90};
    std::uniform_int_distribution<std::int32_t> skill{-200, 900};
    std::uniform_real_distribution<float> percent{-150, 250};
    std::uniform_int_distribution<int> coin{0, 1};
    for (int i = 0; i < 20000; ++i)
    {
        auto const yes = [&] { return coin(random) != 0; };
        Striker const striker{level(random), skill(random), percent(random), percent(random), skill(random), yes(), yes(), yes()};
        Target const target{level(random), skill(random), percent(random), percent(random), percent(random), percent(random), percent(random), yes(), yes(),
            yes(), yes(), yes(), skill(random), percent(random), percent(random)};
        auto const found = table(versions[static_cast<std::size_t>(i) % 3], blows[static_cast<std::size_t>(i / 3) % 3], striker, target);
        double sum = 0;
        for (std::size_t o = 0; o < outcome_count; ++o)
        {
            auto const share = found.share(static_cast<Outcome>(o));
            BOOST_REQUIRE(share >= 0 && share <= 100);
            sum += share;
        }
        BOOST_REQUIRE(std::abs(sum - 100) < 1e-6);
    }
}

BOOST_AUTO_TEST_SUITE_END()
