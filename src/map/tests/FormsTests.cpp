// SPDX-License-Identifier: MIT
// What a form makes of a player, by the rules of its realm and the rows of its client; and a rule that changes while it plays.
#include "map/tests/SpellsPlay.h"

#include "extract/manifest/Manifest.h"
#include "map/world/Controls.h"
#include "rules/Game.h"

#include <cm/paths/Paths.h>

#include <bit>
#include <cmath>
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

// As the official servers of each version told it: a tauren, one that grows, one that is a bear.
BOOST_DATA_TEST_CASE(how_big_it_is, each_version, version)
{
    Play play{version};
    gamedata::Shapes shapes;
    shapes.set(59, {.model = 59, .size = 1.35F, .display = 1.35F});
    shapes.set(777, {.model = 50, .size = 2, .display = 2});
    play.shared_tables->set_shapes(version, shapes);
    play.enter(druid_of(1, tauren, 0, 0, {id::growth, id::growth_too, id::bear}));
    bool const last = version == Expansion::wotlk;
    float const own = version == Expansion::classic ? 1.35F : 1.0F; // what its client does not know by itself
    auto const is = [&](float size, float radius, float reach) {
        auto const near = [&](Field field, float wanted) { return std::abs(std::bit_cast<float>(play.field(1, field)) - wanted) < 0.001F; };
        BOOST_TEST(near(Field::OBJECT_FIELD_SCALE_X, size), std::bit_cast<float>(play.field(1, Field::OBJECT_FIELD_SCALE_X)) << " for " << size);
        BOOST_TEST(near(Field::UNIT_FIELD_BOUNDINGRADIUS, radius), std::bit_cast<float>(play.field(1, Field::UNIT_FIELD_BOUNDINGRADIUS)) << " for " << radius);
        BOOST_TEST(near(Field::UNIT_FIELD_COMBATREACH, last ? 1.5F : reach), std::bit_cast<float>(play.field(1, Field::UNIT_FIELD_COMBATREACH)) << " for " << reach);
    };
    is(own, 0.9747F, 4.05F);
    play.cast(1, id::growth);
    play.turn(2);
    is(own * 1.5F, last ? 0.9747F * 1.5F : 0.9747F, 4.05F);
    play.wait(1500ms); // as long as all spells are
    play.cast(1, id::growth_too); // they add up
    play.turn(2);
    is(own * 1.8F, last ? 0.9747F * 1.8F : 0.9747F, 4.05F);
    // It looks like something else: all of it is reckoned again.
    auto const game = std::to_string(static_cast<int>(version));
    play.world->set_game(realm_with(version, {{{"form_look", game + "/5/6", "display"}, 777}, {{"form_look", game + "/5/6", "colour_of"}, 0}}));
    play.cast(1, id::bear);
    play.turn(2);
    is((version == Expansion::classic ? 2.0F : 1.0F) * 1.8F, 0.208F * 2 * 1.8F, 1.5F * 2 * 1.8F);
    play.cancel(1, Opcode::CMSG_CANCEL_AURA, id::growth);
    play.cancel(1, Opcode::CMSG_CANCEL_AURA, id::growth_too);
    play.cancel(1, Opcode::CMSG_CANCEL_AURA, id::bear);
    play.turn(2);
    is(own, 0.9747F, 4.05F);
    // A realm that has it otherwise.
    play.world->set_game(realm_with(version, {{{"body", game + "/59", "radius"}, 1}}));
    is(own, 1.35F, 4.05F);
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
    // The bodies, as the official servers told them: a tauren, a gnome, a human woman; then a guard who looks like a gnome, by his own display.
    auto const& shapes = tables->shapes(version);
    auto const radius = [&](std::uint32_t one) { return static_cast<float>(game.bodies.at(shapes.of(one).model).radius) * shapes.of(one).size; };
    for (auto const& [one, wanted] : std::initializer_list<std::pair<std::uint32_t, float>>{{59, 0.9747F}, {60, 0.8725F}, {1563, 0.3519F}, {50, 0.208F}, {892, 0.315F}, {2289, 0.408F}, {918, 0.636F}})
        BOOST_TEST(std::abs(radius(one) - wanted) < 0.001F, one << ": " << radius(one));
    BOOST_TEST((shapes.of(59).display == 1.35F && shapes.of(60).display == 1 && std::abs(shapes.of(60).size - 1.25F) < 0.001F));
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
