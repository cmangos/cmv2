// SPDX-License-Identifier: MIT
// The experience of kills seen on official servers, and the edges of the rules.
#include "game/rewards/Kills.h"

#include <boost/test/unit_test.hpp>

#include <array>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

using namespace cm::rewards;
using cm::link::Expansion;

BOOST_AUTO_TEST_SUITE(kills)

BOOST_AUTO_TEST_CASE(alone_as_official_servers_gave_it)
{
    BOOST_TEST(experience_alone(61, {61, Expansion::tbc}) == 540U);
    BOOST_TEST(experience_alone(61, {61, Expansion::classic}) == 350U); // at the same place
    BOOST_TEST(experience_alone(60, {62, Expansion::tbc}) == 589U);     // 588.5
    BOOST_TEST(experience_alone(61, {62, Expansion::tbc}) == 567U);
    BOOST_TEST(experience_alone(70, {62, Expansion::tbc}) == 310U);
    BOOST_TEST(experience_alone(69, {69, Expansion::tbc}) == 580U);
}

BOOST_AUTO_TEST_CASE(above_and_below)
{
    // 5 x 60 + 580 = 880, a twentieth more for each level, four at most.
    for (auto const& [victim, given] : {std::pair{60, 880U}, {61, 924U}, {63, 1012U}, {64, 1056U}, {65, 1056U}, {83, 1056U}})
        BOOST_TEST(experience_alone(60, {static_cast<std::uint8_t>(victim), Expansion::wotlk}) == given, victim);
    // Eight below give still something, nine nothing more.
    for (std::uint8_t level = 40; level <= 80; ++level)
    {
        BOOST_TEST(experience_alone(level, {static_cast<std::uint8_t>(level - 8), Expansion::classic}) > 0U, int{level});
        BOOST_TEST(experience_alone(level, {static_cast<std::uint8_t>(level - 9), Expansion::classic}) == 0U, int{level});
    }
    // By how much one below lessens it: 1 of 17, of 16... of 5.
    for (auto const& [level, reach] : {std::pair{80, 17}, {60, 17}, {59, 16}, {56, 16}, {55, 15}, {52, 15}, {51, 14}, {48, 14}, {47, 13}, {40, 13}, {39, 12}, {30, 12}, {29, 11}, {20, 11}, {19, 9},
             {16, 9}, {15, 8}, {12, 8}, {11, 7}, {10, 7}, {9, 6}, {8, 6}, {7, 5}})
        BOOST_TEST(experience_alone(static_cast<std::uint8_t>(level), {static_cast<std::uint8_t>(level - 1), Expansion::classic, 1000.0 * reach}) ==
                       static_cast<std::uint32_t>((5 * level + 45) * 1000 * (reach - 1)),
            level);
    for (auto const& [level, last] : {std::pair{6, 1}, {10, 4}, {20, 13}, {39, 31}, {40, 31}, {60, 51}, {80, 71}})
    {
        BOOST_TEST(is_gray(static_cast<std::uint8_t>(level), static_cast<std::uint8_t>(last)), level);
        BOOST_TEST(!is_gray(static_cast<std::uint8_t>(level), static_cast<std::uint8_t>(last + 1)), level);
    }
    BOOST_TEST(!is_gray(5, 1));
    BOOST_TEST(experience_alone(1, {1}) == 50U);
}

BOOST_AUTO_TEST_CASE(in_a_group)
{
    // An elite of a dungeon, worth five; one of the group is ten levels above it: for the mean, it counts and brings nothing.
    BOOST_TEST((experience_in_group(70, std::array<std::uint8_t, 5>{70, 70, 69, 69, 80}, {70, Expansion::wotlk, 5}) == 1044U));
    BOOST_TEST((experience_in_group(80, std::array<std::uint8_t, 5>{70, 70, 69, 69, 80}, {70, Expansion::wotlk, 5}) == 0U));
    // All alike: 540 x the rate / how many. Of two, half each.
    for (auto const& [members, given] : {std::pair{1U, 540U}, {2U, 270U}, {3U, 207U}, {4U, 176U}, {5U, 151U}, {14U, 19U}, {40U, 7U}})
        BOOST_TEST((experience_in_group(61, std::vector<std::uint8_t>(members, 61), {61, Expansion::tbc}) == given), members);
    for (std::size_t members = 6; members <= 13; ++members)
        BOOST_TEST((experience_in_group(61, std::vector<std::uint8_t>(members, 61), {61, Expansion::tbc}) == std::nullopt), members);
    BOOST_TEST((experience_in_group(61, {}, {61, Expansion::tbc}) == std::nullopt));
    // Its own gap when it is the lesser: 580 x 60/118 x 1; the other's is 1.05.
    BOOST_TEST((experience_in_group(60, std::array<std::uint8_t, 2>{60, 58}, {60, Expansion::tbc}) == 272U));
}

BOOST_AUTO_TEST_SUITE_END()
