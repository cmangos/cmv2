// SPDX-License-Identifier: MIT
#include <boost/test/unit_test.hpp>

#include "gamedata/StartBars.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <string>
#include <vector>

using namespace cm;
using gamedata::StartBars;
using gamedata::StartButton;
using link::Expansion;

BOOST_AUTO_TEST_SUITE(start_bars)

BOOST_AUTO_TEST_CASE(the_first_line_that_fits_is_the_one)
{
    auto const table = StartBars::parse("# games races classes buttons\n"
                                        "classic,tbc 1,3 1 72:6603 83:item117 # a warrior\r\n"
                                        "* * 1 0:78\n"
                                        "wotlk * 6\n");
    BOOST_TEST_REQUIRE(table.has_value(), (table ? std::string{} : table.error()));
    BOOST_TEST((std::ranges::equal(table->of(Expansion::tbc, 3, 1), std::vector<StartButton>{{72, false, 6603}, {83, true, 117}})));
    BOOST_TEST((std::ranges::equal(table->of(Expansion::wotlk, 3, 1), std::vector<StartButton>{{0, false, 78}})));
    BOOST_TEST(table->of(Expansion::wotlk, 1, 6).empty());
    BOOST_TEST(table->of(Expansion::classic, 1, 2).empty());
}

BOOST_AUTO_TEST_CASE(a_line_that_is_wrong_is_named)
{
    for (std::string const line : {"wotlk", "wotlk 1", "cata 1 1 0:78", "wotlk 32 1 0:78", "* 1 1 78", "* 1 1 :78", "* 1 1 0:", "* 1 1 0:item", "* 1 1 0:0", "* 1 1 120:78",
             "* 1 1 -1:78", "* 1 1 0:16777216", "* 1 1 0:78x", "* 1 1 0:macro5", "* 1 1 0:78 0:6603"})
    {
        auto const table = StartBars::parse("# one\n" + line + "\n");
        BOOST_TEST(!table.has_value(), line);
        if (!table)
            BOOST_TEST(table.error().starts_with("line 2: "), table.error());
    }
}

// Ours: each begins with the attack, but most of the priests, the mages and the warlocks of 3.3.5a.
BOOST_AUTO_TEST_CASE(those_of_the_game)
{
    auto const table = StartBars::read(std::filesystem::path{CM_TABLES} / "start_bars.txt");
    BOOST_TEST_REQUIRE(table.has_value(), (table ? std::string{} : table.error()));
    auto const count = [&](Expansion version) {
        int all = 0;
        for (std::uint8_t race = 1; race < 12; ++race)
            for (std::uint8_t of_class = 1; of_class < 12; ++of_class)
                if (auto const bar = table->of(version, race, of_class); !bar.empty())
                {
                    ++all;
                    // The others begin with their first spell.
                    bool const casts = of_class == 5 || of_class == 8 || of_class == 9;
                    BOOST_TEST((casts || std::ranges::contains(bar, std::uint32_t{6603}, &StartButton::action)));
                }
        return all;
    };
    BOOST_TEST(count(Expansion::classic) == 40);
    BOOST_TEST(count(Expansion::tbc) == 52);
    BOOST_TEST(count(Expansion::wotlk) == 62);
    // As seen on the network: a warrior attacks in all its stances.
    for (auto const button : std::to_array<std::uint8_t>({0, 72, 84, 96, 108}))
        BOOST_TEST(std::ranges::contains(table->of(Expansion::classic, 6, 1), StartButton{button, false, 6603}));
}

BOOST_AUTO_TEST_SUITE_END()
