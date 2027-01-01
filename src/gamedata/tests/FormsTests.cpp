// SPDX-License-Identifier: MIT
// What the forms look like: the texts that say it, and what is made of them with the rows of a client.
#include "gamedata/Forms.h"

#include <boost/test/unit_test.hpp>

#include <string>

using namespace cm::gamedata;

BOOST_AUTO_TEST_SUITE(forms)

BOOST_AUTO_TEST_CASE(what_each_makes_of_whom)
{
    auto const read = read_forms({.looks = "# nothing\n*  1 6 8571\nwotlk 1 4 892 hair # a cat\nclassic 3 0 918\n",
        .colours = "wotlk 1,5 4 both 29407 0 1\nwotlk 1 4 women 29408 4\n", .spells = "*  2 5420\nwotlk 1 3025 7\n"});
    BOOST_TEST_REQUIRE(read.has_value(), read.error());
    auto const& classic = read->at(0);
    auto const& wotlk = read->at(2);
    ShapeshiftForm const row{.id = 1, .displays = {100, 200, 0, 0}};
    ShapeshiftForm const same{.id = 1, .displays = {100, 0, 0, 0}};
    BOOST_TEST(classic.display(1, {.race = 6}, nullptr) == 8571U);
    BOOST_TEST(classic.display(1, {.race = 4}, nullptr) == 0U);
    BOOST_TEST(classic.display(3, {.race = 4}, &row) == 918U); // ours first
    BOOST_TEST(wotlk.display(3, {.race = 4}, &row) == 100U);
    BOOST_TEST(wotlk.display(3, {.race = 4, .of_the_horde = true}, &row) == 200U);
    BOOST_TEST(wotlk.display(3, {.race = 4, .of_the_horde = true}, &same) == 100U);
    BOOST_TEST(wotlk.display(1, {.race = 4, .hair_colour = 1, .skin = 4}, &row) == 29407U);
    BOOST_TEST(wotlk.display(1, {.race = 4, .gender = 1, .hair_colour = 4}, &row) == 29408U);
    BOOST_TEST(wotlk.display(1, {.race = 4, .hair_colour = 4}, &row) == 892U); // a colour without a line
    BOOST_TEST((wotlk.spells.at(1) == std::vector{3025U, 7U}));
    BOOST_TEST((read->at(1).spells.size() == 1U && !classic.spells.contains(1)));
}

BOOST_AUTO_TEST_CASE(a_mistake_is_told)
{
    for (std::string const wrong : {"tbc 1 6", "tbc 0 6 5", "tbc 1 6 0", "tbc 1 300 5", "tbc 1 6 5 fur", "tbc 1 6 5 hair 1", "retail 1 6 5", "tbc 1 6 5\n* 1 6 5", "tbc 1 6 x"})
        BOOST_TEST(!read_forms({.looks = wrong}).has_value(), wrong);
    for (std::string const wrong : {"tbc 1 4 both 5", "tbc 1 0 both 5 1", "tbc 1 4 all 5 1", "tbc 1 4 men 0 1", "tbc 1 4 men 5 256", "tbc 1 4 men 5 1 x", "tbc 1 4 men 5 1\ntbc 1 4 both 6 1"})
        BOOST_TEST(!read_forms({.colours = wrong}).has_value(), wrong);
    for (std::string const wrong : {"tbc 1", "tbc 0 5", "tbc 1 5 x", "tbc 1 5\n* 1 6"})
        BOOST_TEST(!read_forms({.spells = wrong}).has_value(), wrong);
    auto const told = read_forms({.spells = "\ntbc 1"});
    BOOST_TEST(told.error().starts_with("form_spells, line 2: "), told.error());
}

BOOST_AUTO_TEST_SUITE_END()
