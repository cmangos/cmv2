// SPDX-License-Identifier: MIT
#include <boost/test/unit_test.hpp>

#include "gamedata/StartPlaces.h"

#include <initializer_list>
#include <string>

using namespace cm;
using gamedata::StartPlace;
using gamedata::StartPlaces;
using link::Expansion;

BOOST_AUTO_TEST_SUITE(start_places)

BOOST_AUTO_TEST_CASE(the_first_line_that_fits_is_the_one)
{
    auto const table = StartPlaces::parse("# games races classes level  map zone  x y z  direction\n"
                                          "wotlk *   6   55 609 4298  2355.5 -5664.5 426.25 3.5 4342  # the death knights\n"
                                          "\n"
                                          "*     3,7 *   1 0   1    -6240 331 382.5 0 132\r\n"
                                          "tbc,wotlk 11 * 1 530 3524 -3961 -13931 100.5 2 3526\n");
    BOOST_TEST_REQUIRE(table.has_value(), (table ? std::string{} : table.error()));
    BOOST_TEST((table->of(Expansion::wotlk, 3, 6) == StartPlace{55, 609, 4298, 2355.5F, -5664.5F, 426.25F, 3.5F, 4342}));
    BOOST_TEST((table->of(Expansion::wotlk, 3, 1) == StartPlace{1, 0, 1, -6240, 331, 382.5F, 0, 132}));
    BOOST_TEST((table->of(Expansion::classic, 7, 6) == StartPlace{1, 0, 1, -6240, 331, 382.5F, 0, 132}));
    BOOST_TEST(table->of(Expansion::tbc, 11, 1)->map == 530U);
    BOOST_TEST(!table->of(Expansion::classic, 11, 1).has_value());
    BOOST_TEST(!table->of(Expansion::wotlk, 1, 1).has_value());
    BOOST_TEST(!table->of(Expansion::wotlk, 255, 255).has_value());
    BOOST_TEST(StartPlaces::parse("").value().empty());
}

BOOST_AUTO_TEST_CASE(a_line_that_is_wrong_is_named)
{
    for (std::string const line : {"wotlk", "wotlk 1 1 1 0 12 1 2 3 0", "cata 1 1 1 0 12 1 2 3 0 9", "wotlk 0 1 1 0 12 1 2 3 0 9", "wotlk 32 1 1 0 12 1 2 3 0 9",
             "wotlk , 1 1 0 12 1 2 3 0 9", "wotlk 1 1 1 0 12 1 2 3 0 9 9", "wotlk 1 1 1 0 12 99999 2 3 0 9", "wotlk 1 1 1 0 12 nan 2 3 0 9", "wotlk 1 1 1 -1x 12 1 2 3 0 9"})
    {
        auto const table = StartPlaces::parse("# one\n" + line + "\n");
        BOOST_TEST(!table.has_value(), line);
        if (!table)
            BOOST_TEST(table.error().starts_with("line 2: "), table.error());
    }
}

BOOST_AUTO_TEST_SUITE_END()
