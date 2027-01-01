// SPDX-License-Identifier: MIT
// What comes with a spell, and what a form is, as rows of the rules: the originals, and what a realm changes of them.
#include "rules/Game.h"
#include "rules/Wire.h"

#include <boost/test/unit_test.hpp>

#include <string>
#include <vector>

using namespace cm;
using namespace cm::rules;
using link::Expansion;
using spells::Companion;
using When = Companion::When;

namespace
{

using Companions = std::vector<Companion>;

Change sets(std::string table, std::string row, std::string column, double value)
{
    Change out{.cell = {std::move(table), std::move(row), std::move(column)}, .realm = 1, .how = How::sets, .value = value, .by = {.who = Who::mod, .name = "test"}, .at = 1};
    BOOST_TEST(makes_sense(out.cell, out.how, out.value), out.cell.row << " " << out.cell.column);
    return out;
}

Game with(std::vector<Change> const& changed, Expansion version) // as a map has them, over the link
{
    return game_of(the_originals(), from_wire(to_wire(changed, 1)), every_realm, version);
}

} // namespace

BOOST_AUTO_TEST_SUITE(spell_rules)

BOOST_AUTO_TEST_CASE(what_comes_with_the_spells)
{
    auto const& tbc = original_game(Expansion::tbc).companions;
    auto const& wotlk = original_game(Expansion::wotlk).companions;
    BOOST_TEST((tbc.at(642) == Companions{{25771, When::after}}));
    BOOST_TEST((wotlk.at(642) == Companions{{61987, When::after}, {25771, When::after}}));
    BOOST_TEST((wotlk.at(633) == Companions{{61987, When::on_itself}, {25771, When::on_itself}}));
    BOOST_TEST((wotlk.at(45438) == Companions{{41425, When::before}}));
    BOOST_TEST((wotlk.at(61988) == Companions{{61987, When::is_it}, {25771, When::is_it}}));
    BOOST_TEST((!original_game(Expansion::classic).companions.contains(45438) && !original_game(Expansion::classic).companions.contains(25217)));

    auto const now = with({sets("spell_companion", "1/642/1", "*", 0), sets("spell_companion", "1/45438/1", "comes", 1), sets("spell_companion", "1/133/1", "companion", 41425),
                              sets("spell_companion", "1/133/1", "comes", 0), sets("spell_companion", "1/17/2", "companion", 25771)},
        Expansion::tbc).companions;
    BOOST_TEST(!now.contains(642));
    BOOST_TEST((now.at(45438) == Companions{{41425, When::after}}));
    BOOST_TEST((now.at(133) == Companions{{41425, When::before}}));
    BOOST_TEST((now.at(17) == tbc.at(17))); // when it comes was not said
    BOOST_TEST(!makes_sense({"spell_companion", "1/642/1", "comes"}, How::sets, 4));
}

BOOST_AUTO_TEST_CASE(what_the_forms_are)
{
    auto const& classic = original_game(Expansion::classic).forms;
    auto const& tbc = original_game(Expansion::tbc).forms;
    auto const& wotlk = original_game(Expansion::wotlk).forms;
    constexpr std::uint8_t night_elf = 4;
    constexpr std::uint8_t tauren = 6;
    BOOST_TEST(classic.display(3, {.race = night_elf}, nullptr) == 918U);
    BOOST_TEST(classic.display(5, {.race = tauren}, nullptr) == 2289U);
    BOOST_TEST(classic.display(5, {.race = night_elf}, nullptr) == 2281U);
    BOOST_TEST((classic.colours.empty() && tbc.colours.empty()));
    BOOST_TEST(wotlk.colours.size() == (3U * (2U * 8U + 19U + 11U))); // no colour that the client has is missing
    BOOST_TEST(wotlk.display(8, {.race = night_elf, .gender = 1, .hair_colour = 5}, nullptr) == 29415U);
    BOOST_TEST(wotlk.display(1, {.race = tauren, .gender = 1, .skin = 10}, nullptr) == 29409U);
    BOOST_TEST(wotlk.display(1, {.race = tauren, .gender = 0, .skin = 10}, nullptr) == 29410U);
    BOOST_TEST((classic.spells.at(8) == std::vector{9635U, 21178U}));
    BOOST_TEST((classic.spells.at(31) == std::vector{24905U} && wotlk.spells.at(31) == std::vector{24905U, 69366U}));

    auto const now = with({sets("form_look", "1/3/4", "display", 632), sets("form_look", "1/3/4", "colour_of", 1), sets("form_colour", "1/3/4/0/7", "display", 633),
                              sets("form_spell", "1/3/2", "spell", 5421), sets("form_spell", "1/1/1", "*", 0)},
        Expansion::tbc).forms;
    BOOST_TEST(now.display(3, {.race = night_elf, .hair_colour = 7}, nullptr) == 633U);
    BOOST_TEST(now.display(3, {.race = night_elf, .hair_colour = 6}, nullptr) == 632U);
    BOOST_TEST((now.spells.at(3) == std::vector{5419U, 5421U}));
    BOOST_TEST(!now.spells.contains(1));
    BOOST_TEST(!makes_sense({"form_colour", "1/3/4/0", "display"}, How::sets, 5)); // its colour is missing
}

BOOST_AUTO_TEST_SUITE_END()
