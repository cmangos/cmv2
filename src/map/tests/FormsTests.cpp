// SPDX-License-Identifier: MIT
// What a form makes of a player, by the rules of its realm and the rows of its client; and a rule that changes while it plays.
#include "map/tests/SpellsPlay.h"

#include "extract/manifest/Manifest.h"
#include "map/world/Controls.h"
#include "rules/Game.h"

#include <cm/paths/Paths.h>

#include <cstdlib>
#include <utility>

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;

namespace
{

constexpr std::uint8_t druid = 11;
constexpr std::uint8_t night_elf = 4;
constexpr std::uint8_t tauren = 6;

std::shared_ptr<rules::Game const> realm_with(Expansion version, std::vector<std::pair<rules::Cell, double>> const& values)
{
    std::vector<rules::Change> changed;
    for (auto const& [cell, value] : values)
    {
        BOOST_TEST_REQUIRE(rules::makes_sense(cell, rules::How::sets, value));
        changed.push_back({.cell = cell, .realm = 0, .how = rules::How::sets, .value = value, .by = {}, .at = 0});
    }
    return std::make_shared<rules::Game const>(rules::game_of(rules::the_originals(), changed, 1, version));
}

Character druid_of(Guid guid, std::uint8_t race, std::uint8_t skin, std::uint8_t hair, std::vector<std::uint32_t> const& spells)
{
    auto out = Play::character(guid, druid, spells, 70, home_x + static_cast<float>(guid));
    out.identity.race = race;
    out.identity.appearance.skin = skin;
    out.identity.appearance.hair_colour = hair;
    return out;
}

} // namespace

BOOST_AUTO_TEST_SUITE(forms)

BOOST_DATA_TEST_CASE(a_druid_looks_like_its_form, each_version, version)
{
    Play play{version};
    bool const last = version == Expansion::wotlk;
    play.enter(druid_of(1, night_elf, 0, 4, {id::cat, id::bear}));
    play.enter(druid_of(2, tauren, 18, 0, {id::cat, id::bear}));
    play.cast(1, id::bear);
    play.cast(2, id::bear);
    play.turn(2);
    auto const display = [&](Guid who) { return play.field(who, Field::UNIT_FIELD_DISPLAYID); };
    // In 2.4.3 it is the client that says it, and its row is not here.
    BOOST_TEST(display(1) == (last ? 29416U : version == Expansion::classic ? 2281U : play.field(1, Field::UNIT_FIELD_NATIVEDISPLAYID)));
    BOOST_TEST(display(2) == (last ? 29421U : 2289U));
    // A realm has it otherwise, while they play; then no longer.
    auto const game = std::to_string(static_cast<int>(version));
    play.world->set_game(realm_with(version, {{{"form_look", game + "/5/6", "display"}, 777}, {{"form_look", game + "/5/6", "colour_of"}, 0}}));
    BOOST_TEST(display(2) == 777U);
    play.world->set_game(realm_with(version, {}));
    BOOST_TEST(display(2) == (last ? 29421U : 2289U));
    play.cancel(2, Opcode::CMSG_CANCEL_AURA, id::bear);
    play.turn(2);
    BOOST_TEST(display(2) == play.field(2, Field::UNIT_FIELD_NATIVEDISPLAYID));
}

// What goes with a form is what the realm says when it is taken.
BOOST_DATA_TEST_CASE(the_spells_of_a_form, each_version, version)
{
    Play play{version};
    play.enter(druid_of(1, night_elf, 0, 0, {id::cat}));
    auto const game = std::to_string(static_cast<int>(version));
    play.world->set_game(realm_with(version, {{{"form_spell", game + "/1/2", "spell"}, id::nimble}}));
    play.cast(1, id::cat);
    play.turn(2);
    BOOST_TEST(world::has_aura(play.map(1), play.entity(1), id::nimble));
    play.cancel(1, Opcode::CMSG_CANCEL_AURA, id::cat);
    play.turn(2);
    BOOST_TEST(!world::has_aura(play.map(1), play.entity(1), id::nimble));
}

// A weariness that a realm adds, and takes away again, while one plays.
BOOST_DATA_TEST_CASE(what_comes_with_a_spell_may_change, each_version, version)
{
    Play play{version};
    play.enter(1, warrior, {id::sprint}, 70);
    auto const game = std::to_string(static_cast<int>(version));
    auto const comes = [&] {
        play.cast(1, id::sprint);
        play.turn(2);
        bool const out = world::has_aura(play.map(1), play.entity(1), id::takes_more);
        play.cancel(1, Opcode::CMSG_CANCEL_AURA, id::takes_more);
        play.cancel(1, Opcode::CMSG_CANCEL_AURA, id::sprint);
        play.wait(1200s);
        BOOST_TEST(!world::has_aura(play.map(1), play.entity(1), id::takes_more));
        return out;
    };
    std::string const row = game + "/" + std::to_string(id::sprint) + "/1";
    BOOST_TEST(!comes());
    play.world->set_game(realm_with(version, {{{"spell_companion", row, "companion"}, id::takes_more}, {{"spell_companion", row, "comes"}, 1}}));
    BOOST_TEST(comes());
    play.world->set_tables(play.shared_tables); // the client's data read again: the realm has what it had
    BOOST_TEST(comes());
    play.world->set_game(realm_with(version, {}));
    BOOST_TEST(!comes());
}

// With the rows of the clients: each of our rows names a spell that the client has, and a form that it has.
BOOST_DATA_TEST_CASE(those_of_the_clients, each_version, version)
{
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    if (where == nullptr || !extract::find_part(paths::from_utf8(where), version, extract::parts::database))
    {
        BOOST_TEST_MESSAGE("CM_REAL_CLIENT_DATA is not set: passed over");
        return;
    }
    auto const tables = Tables::read(paths::from_utf8(where));
    auto const* const magic = tables->magic(version);
    BOOST_TEST_REQUIRE(magic != nullptr, tables->why_not(version));
    auto const& game = rules::original_game(version);
    for (auto const& [form, all] : game.forms.spells)
        for (auto const spell : all)
            BOOST_TEST(magic->spells.find(spell) != nullptr, "form " << int{form} << ", spell " << spell);
    for (auto const& [of, look] : game.forms.looks)
        BOOST_TEST(magic->spells.forms.find(of.first) != nullptr, "form " << int{of.first});
    for (auto const& [spell, all] : game.companions)
        for (auto const& one : all)
        {
            BOOST_TEST(magic->spells.find(one.spell) != nullptr, one.spell);
            BOOST_TEST((magic->spells.find(spell) != nullptr) == (one.when != spells::Companion::When::is_it), spell);
        }
    // As seen on the official servers, by form and race: a night elf with white hair, a tauren that is all white.
    auto const display = [&](std::uint8_t form, std::uint8_t race) {
        return game.forms.display(form, {.race = race, .gender = 0, .hair_colour = 4, .skin = 18, .of_the_horde = race == tauren}, magic->spells.forms.find(form));
    };
    bool const first = version == Expansion::classic;
    bool const last = version == Expansion::wotlk;
    BOOST_TEST(display(1, night_elf) == (last ? 29408U : 892U));
    BOOST_TEST(display(1, tauren) == (last ? 29409U : 8571U));
    BOOST_TEST(display(2, tauren) == 864U);
    BOOST_TEST(display(3, night_elf) == 918U);
    BOOST_TEST(display(3, tauren) == 918U);
    BOOST_TEST(display(4, night_elf) == 2428U);
    BOOST_TEST(display(8, night_elf) == (last ? 29416U : 2281U));
    BOOST_TEST(display(8, tauren) == (last ? 29421U : 2289U));
    BOOST_TEST(display(16, tauren) == 4613U);
    BOOST_TEST(display(17, tauren) == 0U);
    BOOST_TEST(display(27, night_elf) == (first ? 0U : 21243U));
    BOOST_TEST(display(27, tauren) == (first ? 0U : 21244U));
    BOOST_TEST(display(28, tauren) == 0U);
    BOOST_TEST(display(29, night_elf) == (first ? 0U : 20857U));
    BOOST_TEST(display(29, tauren) == (first ? 0U : 20872U));
    BOOST_TEST(display(31, night_elf) == 15374U);
    BOOST_TEST(display(31, tauren) == 15375U);
    BOOST_TEST(display(32, night_elf) == 16031U);
}

BOOST_AUTO_TEST_SUITE_END()
