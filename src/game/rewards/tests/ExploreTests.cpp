// SPDX-License-Identifier: MIT
// What a place is worth to who discovers it, on a few lines of the original table.
#include "game/rewards/Explore.h"

#include <boost/test/unit_test.hpp>

using namespace cm;
using namespace cm::rewards;

BOOST_AUTO_TEST_SUITE(places)

// As official servers gave it: the level of who came, that of the place, what it earned.
BOOST_AUTO_TEST_CASE(what_was_given)
{
    ExploreTable const table{{5, 45}, {8, 70}, {13, 90}, {33, 290}, {46, 575}, {50, 680}, {55, 815}, {60, 955}, {80, 2200}};
    ExploreTerms const terms{.above = 5, .below = 5, .loss = 5, .least = 10};
    struct Seen
    {
        std::uint8_t level;
        std::int32_t place;
        std::uint32_t given;
    };
    for (auto const& [level, place, given] : {Seen{3, 53, 70}, {8, 14, 90}, {55, 60, 955}, {60, 55, 815}, {61, 55, 774}, {56, 50, 646}, {58, 50, 578}, {58, 46, 373}, {72, 33, 29}, {58, 5, 4}, {79, 80, 2200}})
        BOOST_TEST(experience_of_place(table, terms, place, level) == given, int{level} << " in " << place);
    BOOST_TEST(experience_of_place(table, terms, 0, 10) == 0U);
    BOOST_TEST(experience_of_place(table, terms, -1, 10) == 0U);
    BOOST_TEST(experience_of_place({}, terms, 5, 5) == 0U);
    BOOST_TEST(experience_of_place(table, terms, 90, 90) == 2200U); // beyond the table
    BOOST_TEST(experience_of_place(table, {.above = 0, .below = 0, .loss = 50, .least = 0}, 50, 52) == 0U);
}

BOOST_AUTO_TEST_CASE(its_text)
{
    auto const read = read_explore_table("# nothing\nclassic 1 ~5\ntbc,wotlk 1 6 # a remark\n");
    BOOST_TEST_REQUIRE(read.has_value());
    BOOST_TEST((read->at(0) == ExploreTable{{1, 5}} && read->at(1) == ExploreTable{{1, 6}} && read->at(2) == read->at(1)));
    for (std::string const wrong : {"tbc 1", "tbc 0 5", "tbc 1 x", "tbc 1 5 6", "retail 1 5", "tbc 1 5\n* 1 5"})
        BOOST_TEST(!read_explore_table(wrong).has_value(), wrong);
}

BOOST_AUTO_TEST_SUITE_END()
