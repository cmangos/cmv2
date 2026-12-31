// SPDX-License-Identifier: MIT
// Rage: what official strikes said they gave; the three versions; the strike a parry brings sooner.
#include "game/combat/Rage.h"

#include <boost/test/unit_test.hpp>

#include <array>
#include <cstdlib>

using namespace cm::combat;

BOOST_AUTO_TEST_SUITE(rage)

// A warrior of level 80 whose weapon has 2.5 seconds, hasted to 2.3, and one of level 45 with another of 2.5, slowed then hasted: 3.3.
BOOST_AUTO_TEST_CASE(official_strikes)
{
    struct Seen
    {
        std::int32_t level;
        double damage;
        bool critical;
        std::uint32_t rage;
    };
    constexpr std::array seen{
        Seen{80, 951, false, 122}, Seen{80, 959, false, 123}, Seen{80, 982, false, 125}, Seen{80, 790, false, 109}, Seen{80, 1058, false, 131},
        Seen{80, 1749, true, 232}, Seen{80, 1777, true, 235}, Seen{80, 1894, true, 244}, Seen{80, 1985, true, 252}, Seen{80, 2236, true, 273},
        Seen{45, 112, false, 69},  Seen{45, 119, false, 70},  Seen{45, 101, false, 66},  Seen{45, 227, true, 138},  Seen{45, 219, true, 136},
    };
    for (auto const& strike : seen)
    {
        auto const found = rage_of_striking(Expansion::wotlk, strike.level, {.damage = strike.damage, .weapon_ms = 2500, .critical = strike.critical});
        BOOST_TEST(std::abs(static_cast<int>(found) - static_cast<int>(strike.rage)) <= 1, strike.damage << ": " << found << ", seen " << strike.rage);
    }
}

BOOST_AUTO_TEST_CASE(conversion_by_level)
{
    // Read level by level.
    constexpr std::array seen{std::pair{8, 20.2}, std::pair{19, 60.1}, std::pair{34, 113.8}, std::pair{44, 162.5}, std::pair{50, 188.2}, std::pair{60, 230.4},
        std::pair{70, 274.6}, std::pair{71, 288.4}, std::pair{75, 352.6}, std::pair{80, 453.0}, std::pair{81, 476.6}, std::pair{82, 501.1}, std::pair{83, 527.1}};
    for (auto const& [level, c] : seen)
        BOOST_TEST(rage_conversion(Expansion::wotlk, level) == c, boost::test_tools::tolerance(0.003));
    for (std::int32_t level = 1; level < 100; ++level)
        BOOST_TEST(rage_conversion(Expansion::wotlk, level + 1) > rage_conversion(Expansion::wotlk, level));
    BOOST_TEST(rage_conversion(Expansion::wotlk, 0) == rage_conversion(Expansion::wotlk, 1));
}

// A strike of 5 of a new warrior: 5 points before 3.x, as everywhere; three times that by the curve of 3.x.
BOOST_AUTO_TEST_CASE(low_levels_before_wotlk)
{
    for (auto const version : {Expansion::classic, Expansion::tbc})
    {
        BOOST_TEST(rage_conversion(version, 1) == 7.5, boost::test_tools::tolerance(0.001));
        BOOST_TEST(rage_conversion(version, 20) == 72.42, boost::test_tools::tolerance(0.001));
        BOOST_TEST(rage_conversion(version, 60) == rage_conversion(Expansion::wotlk, 60));
        BOOST_TEST(rage_of_being_struck(version, 1, 1, 6) == 20U);
    }
    BOOST_TEST(rage_of_striking(Expansion::classic, 1, {.damage = 5, .weapon_ms = 2900}) == 50U);
    BOOST_TEST(rage_of_striking(Expansion::wotlk, 1, {.damage = 5, .weapon_ms = 2900}) == 126U);
}

BOOST_AUTO_TEST_CASE(the_versions)
{
    auto const damage = rage_conversion(Expansion::wotlk, 60) * 2;
    RageStrike const strike{.damage = damage, .weapon_ms = 2000};
    BOOST_TEST(rage_of_striking(Expansion::classic, 60, strike) == 150U); // the weapon's time counts for nothing
    BOOST_TEST(rage_of_striking(Expansion::tbc, 60, strike) == 110U);
    BOOST_TEST(rage_of_striking(Expansion::wotlk, 60, strike) == 110U);
    BOOST_TEST(rage_of_striking(Expansion::tbc, 60, {.damage = damage, .weapon_ms = 2000, .critical = true}) == 145U);
    BOOST_TEST(rage_of_striking(Expansion::tbc, 60, {.damage = damage, .weapon_ms = 2000, .off_hand = true}) == 93U); // 92.5
    // A small strike: 15 x damage / c at most.
    BOOST_TEST(rage_of_striking(Expansion::tbc, 60, {.damage = rage_conversion(Expansion::wotlk, 60) / 10, .weapon_ms = 3800}) == 15U);
    BOOST_TEST(rage_of_striking(Expansion::tbc, 60, {.damage = 0, .weapon_ms = 3800}) == 0U);
    BOOST_TEST(rage_of_being_struck(Expansion::classic, 60, 63, rage_conversion(Expansion::wotlk, 60)) == 25U);
    BOOST_TEST(rage_of_being_struck(Expansion::tbc, 60, 63, rage_conversion(Expansion::wotlk, 60)) == 25U);
    // 3.x, seen: 112 left of a strike of level 62 by 8,331 of armour (249 without): 13 tenths. 141 of level 58 (361): 21.
    BOOST_TEST(rage_of_being_struck(Expansion::wotlk, 70, 62, 249) == 13U);
    BOOST_TEST(std::abs(static_cast<int>(rage_of_being_struck(Expansion::wotlk, 70, 58, 361)) - 21) <= 1);
    BOOST_TEST(rage_of_being_struck(Expansion::wotlk, 70, 62, 0) == 0U);
}

BOOST_AUTO_TEST_CASE(a_parry)
{
    BOOST_TEST(after_a_parry(2000, 2000) == 1200U);
    BOOST_TEST(after_a_parry(1201, 2000) == 401U);
    BOOST_TEST(after_a_parry(1000, 2000) == 400U);
    BOOST_TEST(after_a_parry(401, 2000) == 400U);
    BOOST_TEST(after_a_parry(300, 2000) == 300U);
    BOOST_TEST(after_a_parry(0, 2000) == 0U);
    BOOST_TEST(after_a_parry(0, 0) == 0U);
}

BOOST_AUTO_TEST_SUITE_END()
