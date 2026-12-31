// SPDX-License-Identifier: MIT
// What a quest gives, on amounts invented for these tests.
#include "game/rewards/Quests.h"

#include <boost/test/unit_test.hpp>

#include <array>
#include <cstdint>
#include <optional>
#include <utility>

using namespace cm::rewards;
using cm::link::Expansion;

namespace
{

QuestTables with(int level, std::uint32_t experience, std::uint32_t money = 0)
{
    QuestTables out;
    out.set_experience(static_cast<std::uint8_t>(level), 1, experience);
    out.set_money(static_cast<std::uint8_t>(level), 2, money);
    return out;
}
constexpr QuestWorth of_level(int level) { return {.level = level, .experience_difficulty = 1, .money_difficulty = 2}; }

} // namespace

BOOST_AUTO_TEST_SUITE(quests)

BOOST_AUTO_TEST_CASE(what_is_not_in_the_tables_is_unknown_and_not_zero)
{
    QuestTables tables;
    auto const none = std::optional<std::uint32_t>{};
    BOOST_TEST((experience_of(tables, of_level(20), 20) == none));
    BOOST_TEST((money_of(tables, of_level(20), 20) == none));
    for (auto const version : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
    {
        BOOST_TEST((money_for_experience(version, tables, of_level(20), 20) == none));
        BOOST_TEST((gift_of(version, tables, of_level(20), 20, false) == QuestGift{none, none}));
        BOOST_TEST((gift_of(version, tables, of_level(20), 80, true) == QuestGift{0, none}));
        // Half of it known is not enough at the last level, whichever half.
        tables = {};
        tables.set_money(20, 2, 90);
        BOOST_TEST((gift_of(version, tables, of_level(20), 80, true) == QuestGift{0, none}));
        BOOST_TEST((gift_of(version, tables, of_level(20), 20, false) == QuestGift{none, 90}));
        tables = {};
        tables.set_experience(20, 1, 90);
        BOOST_TEST((gift_of(version, tables, of_level(20), 80, true) == QuestGift{0, none}));
        tables = {};
    }
    // A quest that gives none says so by its difficulty: that is known. So is a 0 that somebody wrote.
    BOOST_TEST((gift_of(Expansion::tbc, tables, {.level = 20}, 20, false) == QuestGift{0, 0}));
    BOOST_TEST((gift_of(Expansion::tbc, tables, {.level = 20}, 70, true) == QuestGift{0, 0}));
    tables.set_experience(20, 1, 0);
    BOOST_TEST((experience_of(tables, of_level(20), 20) == 0U));
}

BOOST_AUTO_TEST_CASE(each_level_and_difficulty_has_its_own)
{
    QuestTables tables;
    auto const amount = [](int level, int difficulty) { return static_cast<std::uint32_t>(level * 10 + difficulty); };
    for (std::uint8_t level = 0; level < 255; ++level)
        for (std::uint8_t difficulty = 0; difficulty <= 10; ++difficulty)
        {
            tables.set_experience(level, difficulty, amount(level, difficulty));
            tables.set_money(level, difficulty, amount(level, difficulty) + 1);
        }
    for (int level = -2; level < 300; ++level)
        for (std::uint8_t difficulty = 1; difficulty <= 10; ++difficulty)
        {
            bool const there = level >= 1 && level <= 100 && difficulty <= 8;
            BOOST_TEST_REQUIRE((tables.experience(level, difficulty) == (there ? std::optional{amount(level, difficulty)} : std::nullopt)), level << "/" << int{difficulty});
            BOOST_TEST_REQUIRE((tables.money(level, difficulty) == (there ? std::optional{amount(level, difficulty) + 1} : std::nullopt)));
        }
}

BOOST_AUTO_TEST_CASE(less_and_less_from_six_levels_above_it)
{
    auto const tables = with(30, 10'000, 777);
    for (auto const& [above, given] : {std::pair{-9, 10'000U}, {0, 10'000U}, {5, 10'000U}, {6, 8000U}, {7, 6000U}, {8, 4000U}, {9, 2000U}, {10, 1000U}, {11, 1000U}, {50, 1000U}})
    {
        auto const level = static_cast<std::uint8_t>(30 + above);
        BOOST_TEST((experience_of(tables, of_level(30), level) == given), above);
        BOOST_TEST((money_of(tables, of_level(30), level) == 777U), above); // whoever does it
    }
}

BOOST_AUTO_TEST_CASE(rounded_after_it_is_lessened)
{
    for (auto const& [table, given] : {std::pair{0U, 0U}, {2U, 0U}, {3U, 5U}, {100U, 100U}, {97U, 95U}, {98U, 100U}, {104U, 100U}, {105U, 110U}, {500U, 500U}, {496U, 500U}, {512U, 500U},
             {513U, 525U}, {1000U, 1000U}, {987U, 975U}, {988U, 1000U}, {1024U, 1000U}, {1025U, 1050U}, {7074U, 7050U}, {7075U, 7100U}})
        BOOST_TEST((experience_of(with(30, table), of_level(30), 30) == given), table);
    // 7,070 x 0.4 = 2,828: 2,850. Rounded before, it would be 7,050 x 0.4 = 2,820: 2,800.
    BOOST_TEST((experience_of(with(30, 7070), of_level(30), 38) == 2850U));
    // Its tenth falls under the steps of the great ones: 707 is 700, not 750.
    BOOST_TEST((experience_of(with(30, 7070), of_level(30), 45) == 700U));
}

BOOST_AUTO_TEST_CASE(a_quest_of_every_level_is_of_that_of_the_character)
{
    auto tables = with(30, 3000, 40);
    tables.set_experience(50, 1, 5000);
    tables.set_money(50, 2, 60);
    BOOST_TEST((gift_of(Expansion::wotlk, tables, of_level(-1), 30, false) == QuestGift{3000, 40}));
    BOOST_TEST((gift_of(Expansion::wotlk, tables, of_level(-1), 50, false) == QuestGift{5000, 60}));
    BOOST_TEST((experience_of(tables, of_level(-1), 40) == std::optional<std::uint32_t>{}));
    BOOST_TEST((experience_of(tables, of_level(0), 30) == std::optional<std::uint32_t>{})); // no such quest
}

BOOST_AUTO_TEST_CASE(copper_for_the_experience)
{
    struct Case
    {
        Expansion version;
        int level;
        std::uint32_t copper; // for 1,000
    };
    for (auto const& one : {Case{Expansion::classic, 10, 600}, {Expansion::classic, 50, 600}, {Expansion::classic, 51, 1200}, {Expansion::classic, 52, 2400}, {Expansion::classic, 54, 4800},
             {Expansion::classic, 55, 6000}, {Expansion::classic, 60, 6000}, {Expansion::tbc, 60, 600}, {Expansion::tbc, 61, 1200}, {Expansion::tbc, 63, 3600}, {Expansion::tbc, 65, 6000},
             {Expansion::tbc, 73, 6000}, {Expansion::wotlk, 70, 600}, {Expansion::wotlk, 71, 1200}, {Expansion::wotlk, 74, 4800}, {Expansion::wotlk, 75, 6000}, {Expansion::wotlk, 80, 6000}})
        BOOST_TEST((money_for_experience(one.version, with(one.level, 1000), of_level(one.level), 80) == one.copper), int(one.version) << " " << one.level);
    // Rounded to 50 (a half down), 100, 250, 500 (a half up), then six tenths of it; the level of the character changes nothing.
    for (auto const& [table, copper] : {std::pair{25U, 0U}, {26U, 30U}, {75U, 30U}, {76U, 60U}, {525U, 300U}, {575U, 330U}, {980U, 600U}, {1040U, 600U}, {1050U, 660U}, {4940U, 2940U}, {5120U, 3000U}, {5130U, 3150U}, {9800U, 5850U},
             {10'240U, 6000U}, {10'250U, 6300U}})
        BOOST_TEST((money_for_experience(Expansion::wotlk, with(20, table), of_level(20), 80) == copper), table);
    // Rounded once it is multiplied: 1,240 x 2 = 2,480, 2,500; and 1,200 x 2 before.
    BOOST_TEST((money_for_experience(Expansion::tbc, with(61, 1240), of_level(61), 70) == 1500U));
}

BOOST_AUTO_TEST_CASE(at_the_last_level)
{
    auto const rich = with(40, 1000, 2000); // 600 for the experience
    auto const poor = with(40, 1000, 100);
    BOOST_TEST((gift_of(Expansion::tbc, rich, of_level(40), 70, true) == QuestGift{0, 2600}));
    BOOST_TEST((gift_of(Expansion::tbc, poor, of_level(40), 70, true) == QuestGift{0, 700}));
    for (auto const version : {Expansion::classic, Expansion::wotlk})
    {
        BOOST_TEST((gift_of(version, rich, of_level(40), 80, true) == QuestGift{0, 2000}));
        BOOST_TEST((gift_of(version, poor, of_level(40), 80, true) == QuestGift{0, 600}));
    }
    BOOST_TEST((gift_of(Expansion::tbc, rich, of_level(40), 69, false) == QuestGift{100, 2000})); // one level before
}

BOOST_AUTO_TEST_CASE(amounts_that_somebody_exaggerates)
{
    auto const tables = with(80, most_money, most_money);
    BOOST_TEST((gift_of(Expansion::tbc, tables, of_level(80), 70, true) == QuestGift{0, most_money}));
    BOOST_TEST((gift_of(Expansion::wotlk, tables, of_level(80), 80, true) == QuestGift{0, most_money}));
    BOOST_TEST((experience_of(tables, of_level(80), 80) == 2'147'483'650U));
}

BOOST_AUTO_TEST_SUITE_END()
