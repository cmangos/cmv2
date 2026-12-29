// SPDX-License-Identifier: MIT
#include <boost/test/unit_test.hpp>

#include "gamedata/StartStats.h"

#include <initializer_list>
#include <string>

using namespace cm;
using gamedata::StartStat;
using gamedata::StartStats;
using link::Expansion;

BOOST_AUTO_TEST_SUITE(start_stats)

BOOST_AUTO_TEST_CASE(the_first_line_that_fits_is_the_one)
{
    auto const table = StartStats::parse("# games races classes  health mana  experience\n"
                                         "wotlk *   6   2169 0 148200\n"
                                         "*     1   8   52 165 400 # a mage\n"
                                         "*     *   *   50 0 400\n");
    BOOST_TEST_REQUIRE(table.has_value(), (table ? std::string{} : table.error()));
    BOOST_TEST((table->of(Expansion::wotlk, 1, 6) == StartStat{2169, 0, 148200}));
    BOOST_TEST((table->of(Expansion::tbc, 1, 8) == StartStat{52, 165, 400}));
    BOOST_TEST((table->of(Expansion::classic, 2, 1) == StartStat{50, 0, 400}));
    BOOST_TEST(!table->of(Expansion::wotlk, 200, 1).has_value());
}

BOOST_AUTO_TEST_CASE(a_line_that_is_wrong_is_named)
{
    for (std::string const line : {"wotlk", "wotlk 1 1 50 0", "cata 1 1 50 0 400", "wotlk 1 1 0 0 400", "wotlk 1 1 50 -1 400", "wotlk 1 1 50 0 400 9"})
    {
        auto const table = StartStats::parse("# one\n" + line + "\n");
        BOOST_TEST(!table.has_value(), line);
        if (!table)
            BOOST_TEST(table.error().starts_with("line 2: "), table.error());
    }
}

BOOST_AUTO_TEST_SUITE_END()
