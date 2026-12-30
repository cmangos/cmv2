// SPDX-License-Identifier: MIT
// Spells of magic: the frequencies of official ones, missed by level and resisted by steps; what is resisted whole; the versions.
#include "game/combat/Magic.h"

#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>

using namespace cm::combat;

namespace
{

// How often each share comes, by many even rolls.
std::map<int, double> shares(Expansion version, double average)
{
    std::map<int, double> out; // hundredths -> how often
    constexpr int rolls = 20000;
    for (int i = 0; i < rolls; ++i)
        out[static_cast<int>(std::lround(resisted_share(version, average, (i + 0.5) / rolls) * 100))] += 1.0 / rolls;
    return out;
}
double mean(std::map<int, double> const& of)
{
    double sum = 0;
    for (auto const& [share, often] : of)
        sum += share * often / 100;
    return sum;
}

} // namespace

BOOST_AUTO_TEST_SUITE(magic)

BOOST_AUTO_TEST_CASE(official_misses)
{
    // 3.x, a creature on a creature, then on a player; what was seen.
    constexpr std::array on_creatures{std::pair{-2, 2.26}, std::pair{-1, 2.97}, std::pair{0, 3.29}, std::pair{1, 5.22}, std::pair{2, 5.91}, std::pair{3, 16.97}};
    for (auto const& [above, seen] : on_creatures)
        BOOST_TEST(std::abs(magic_miss_chance(Expansion::wotlk, 70, 0, {.level = 70 + above}) - seen) < 0.8);
    constexpr std::array on_players{std::pair{-1, 3.87}, std::pair{0, 4.26}, std::pair{1, 5.42}, std::pair{2, 6.17}, std::pair{3, 13.87}, std::pair{4, 20.35},
        std::pair{5, 25.84}, std::pair{6, 32.96}};
    for (auto const& [above, seen] : on_players)
        BOOST_TEST(std::abs(magic_miss_chance(Expansion::wotlk, 60, 0, {.level = 60 + above, .of_a_player = true}) - seen) < 1.3);
    BOOST_TEST(magic_miss_chance(Expansion::wotlk, 80, 17, {.level = 83}) < 1e-6);
    BOOST_TEST(magic_miss_chance(Expansion::tbc, 70, 17, {.level = 73}) == 1.0); // always one in a hundred
    BOOST_TEST(magic_miss_chance(Expansion::tbc, 70, 0, {.level = 60}) == 1.0);
    BOOST_TEST(magic_miss_chance(Expansion::wotlk, 80, 0, {.level = 70}) == 0.0);
    BOOST_TEST(magic_miss_chance(Expansion::wotlk, 1, 0, {.level = 80}) == 100.0);
}

BOOST_AUTO_TEST_CASE(official_shares_resisted)
{
    // 3.x, casters of level 83 on one with 130 of resistance: 7,703 spells.
    MagicTarget target{.level = 80, .resistance = 130, .of_a_player = true};
    auto const average = average_resisted(Expansion::wotlk, 83, 0, target);
    BOOST_TEST(std::abs(average - 0.2135) < 0.003);
    auto found = shares(Expansion::wotlk, average);
    BOOST_TEST(std::abs(found[0] - 0.02) < 0.03);
    BOOST_TEST(std::abs(found[10] - 0.226) < 0.03);
    BOOST_TEST(std::abs(found[20] - 0.455) < 0.03);
    BOOST_TEST(std::abs(found[30] - 0.26) < 0.03);
    BOOST_TEST(std::abs(found[40] - 0.03) < 0.02);
    target.resistance = 75; // 10,798
    BOOST_TEST(std::abs(average_resisted(Expansion::wotlk, 83, 0, target) - 0.1341) < 0.003);
    // The lower levels: 0.27 of 70 at 72, 0.32 of 60 at 63, 0.13 of 35 at 75.
    target.resistance = 70;
    BOOST_TEST(std::abs(average_resisted(Expansion::wotlk, 72, 0, target) - 0.2686) < 0.013);
    target.resistance = 60;
    BOOST_TEST(std::abs(average_resisted(Expansion::wotlk, 63, 0, target) - 0.3227) < 0.016);
    target.resistance = 35;
    BOOST_TEST(std::abs(average_resisted(Expansion::wotlk, 75, 0, target) - 0.1263) < 0.018);
    // A creature three levels above, holy too: 55 % whole, then a tenth, two tenths.
    for (bool const holy : {false, true})
    {
        MagicTarget const boss{.level = 83, .holy = holy};
        BOOST_TEST(average_resisted(Expansion::wotlk, 80, 0, boss) == 0.06, boost::test_tools::tolerance(1e-9));
        found = shares(Expansion::wotlk, 0.06);
        BOOST_TEST(std::abs(found[0] - 0.55) < 0.001);
        BOOST_TEST(std::abs(found[10] - 0.30) < 0.001);
        BOOST_TEST(std::abs(found[20] - 0.15) < 0.001);
    }
    // 2.4.1, players on creatures of their level and creatures on players: by quarters, 94.5, 3.8, 1.3 % for an average of 1.78 %.
    found = shares(Expansion::tbc, 0.0178);
    BOOST_TEST(std::abs(found[0] - 0.945) < 0.005);
    BOOST_TEST(std::abs(found[25] - 0.038) < 0.005);
    BOOST_TEST(std::abs(found[50] - 0.013) < 0.006);
}

BOOST_AUTO_TEST_CASE(the_average_is_the_average)
{
    for (int i = 0; i <= 75; ++i)
    {
        auto const average = i / 100.0;
        BOOST_TEST(std::abs(mean(shares(Expansion::wotlk, average)) - average) < 0.001);
        // Before, the last quarter is said by whole_resisted_chance().
        auto const whole = whole_resisted_chance(Expansion::tbc, average, false) / 100;
        BOOST_TEST(std::abs(mean(shares(Expansion::tbc, average)) + (whole / 4) - average) < 0.001);
    }
    BOOST_TEST(resisted_share(Expansion::tbc, 0.75, 0.999999) == 0.75);
    BOOST_TEST(resisted_share(Expansion::wotlk, 0, 0.5) == 0.0);
    BOOST_TEST(resisted_share(Expansion::tbc, -0.1, 0.5) == -0.1);
}

BOOST_AUTO_TEST_CASE(resistance_before_3_3_5a)
{
    MagicTarget target{.level = 60, .resistance = 100, .of_a_player = true};
    BOOST_TEST(average_resisted(Expansion::classic, 60, 0, target) == 0.25, boost::test_tools::tolerance(1e-9));
    BOOST_TEST(average_resisted(Expansion::classic, 60, 40, target) == 0.15, boost::test_tools::tolerance(1e-9));
    BOOST_TEST(average_resisted(Expansion::classic, 60, 400, target) == 0.0);
    BOOST_TEST(average_resisted(Expansion::classic, 10, 0, target) == 0.75); // as level 20 counts; never more than three quarters
    target.resistance = -30;
    BOOST_TEST(average_resisted(Expansion::classic, 60, 20, target) == -0.1, boost::test_tools::tolerance(1e-9));
    target = {.level = 63, .resistance = 0};
    BOOST_TEST(average_resisted(Expansion::classic, 60, 0, target) == 0.06, boost::test_tools::tolerance(1e-9));
    target = {.level = 60, .resistance = 100, .holy = true};
    BOOST_TEST(average_resisted(Expansion::classic, 60, 0, target) == 0.0);
}

BOOST_AUTO_TEST_CASE(all_or_nothing_spells)
{
    cm::gamedata::Spell frostbolt; // it slows, then hurts
    frostbolt.effect = {6, 2, 0};
    frostbolt.effect_aura = {33, 0, 0};
    BOOST_TEST(all_or_nothing(Expansion::classic, frostbolt));
    BOOST_TEST(all_or_nothing(Expansion::tbc, frostbolt));
    BOOST_TEST(!all_or_nothing(Expansion::wotlk, frostbolt));
    cm::gamedata::Spell fireball; // it hurts, then burns
    fireball.effect = {2, 6, 0};
    fireball.effect_aura = {0, 3, 0};
    cm::gamedata::Spell polymorph;
    polymorph.effect = {6, 6, 0};
    polymorph.effect_aura = {5, 56, 0};
    cm::gamedata::Spell corruption;
    corruption.effect = {6, 3, 64};
    corruption.effect_aura = {3, 0, 0};
    for (auto const version : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
    {
        BOOST_TEST(!all_or_nothing(version, fireball));
        BOOST_TEST(all_or_nothing(version, polymorph));
        BOOST_TEST(all_or_nothing(version, corruption));
        BOOST_TEST(!all_or_nothing(version, {}));
        BOOST_TEST(whole_resisted_chance(version, 0.3, true) == 30.0, boost::test_tools::tolerance(1e-9));
        BOOST_TEST(whole_resisted_chance(version, -0.3, true) == 0.0);
    }
    BOOST_TEST(whole_resisted_chance(Expansion::tbc, 0.75, false) == 25.0, boost::test_tools::tolerance(1e-9));
    BOOST_TEST(whole_resisted_chance(Expansion::wotlk, 0.75, false) == 0.0);
}

BOOST_AUTO_TEST_CASE(what_the_client_is_told)
{
    MagicChances const chances{.missed = 10, .resisted = 20};
    BOOST_TEST((magic_outcome(Expansion::wotlk, chances, 0.05) == MagicOutcome::missed));
    BOOST_TEST((magic_outcome(Expansion::tbc, chances, 0.05) == MagicOutcome::resisted));
    BOOST_TEST((magic_outcome(Expansion::classic, chances, 0.05) == MagicOutcome::resisted));
    BOOST_TEST((magic_outcome(Expansion::wotlk, chances, 0.2) == MagicOutcome::resisted));
    BOOST_TEST((magic_outcome(Expansion::wotlk, chances, 0.31) == MagicOutcome::landed));
    BOOST_TEST(magic_critical_chance(true, 20, -5) == 15.0);
    BOOST_TEST(magic_critical_chance(true, 20, 500) == 100.0);
    BOOST_TEST(magic_critical_chance(false, 20, 0) == 0.0);
}

BOOST_AUTO_TEST_SUITE_END()
