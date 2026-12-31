// SPDX-License-Identifier: MIT
// What the immunities stop, let through and take away: kind by kind, then with the clients' own spells.
#include "game/spells/Immunities.h"

#include "game/spells/Attributes.h"
#include "gamedata/ClientData.h"
#include "gamedata/SpellTables.h"

#include "SomeSpells.h"
#include "extract/manifest/Manifest.h"

#include <cm/paths/Paths.h>

#include <boost/test/unit_test.hpp>

#include <array>
#include <cstdlib>
#include <ostream>
#include <vector>

using namespace cm::spells;
using cm::gamedata::Spell;
using cm::link::Expansion;
using cm::spells::test::made;

namespace cm::spells
{

inline std::ostream& boost_test_print_type(std::ostream& to, Stopped const& it)
{
    return to << (it.whole ? "whole " : "") << static_cast<int>(it.effects);
}

} // namespace cm::spells

namespace
{

constexpr std::uint8_t holy = 2;
constexpr std::uint8_t frost = 16;
constexpr Stopped nothing{};

Spell against(std::uint16_t aura, std::int32_t what, std::uint8_t mechanic = 0)
{
    return made([&](Spell& spell) {
        spell.effect = {6, 0, 0};
        spell.effect_aura = {aura, 0, 0};
        spell.effect_misc_value = {what, 0, 0};
        spell.mechanic = mechanic;
        spell.school_mask = holy;
    });
}
Stopped by(Spell const& immunity, Spell const& what, bool harmful = true, std::uint8_t effects = 7, bool immunity_harms = false)
{
    std::array const all{Immunity{&immunity, 0, immunity_harms}};
    return stopped(all, {.spell = what, .effects = effects, .harmful = harmful});
}

// Damage, and a slow beside it.
Spell frostbolt()
{
    return made([](Spell& spell) {
        spell.effect = {6, 2, 0};
        spell.effect_aura = {33, 0, 0};
        spell.effect_mechanic = {11, 0, 0};
        spell.school_mask = frost;
        spell.dispel_type = 1;
        spell.defense_type = 1;
    });
}
Spell hammer()
{
    return made([](Spell& spell) {
        spell.effect = {6, 0, 0};
        spell.effect_aura = {12, 0, 0};
        spell.mechanic = 12;
        spell.school_mask = holy;
        spell.dispel_type = 1;
    });
}

} // namespace

BOOST_AUTO_TEST_SUITE(immunities)

BOOST_AUTO_TEST_CASE(by_kind)
{
    auto const bolt = frostbolt();
    auto const whole = Stopped{.whole = true, .effects = 3};
    // Schools: all of it; another school: nothing.
    BOOST_TEST(by(against(39, 127), bolt) == whole);
    BOOST_TEST(by(against(39, frost), bolt) == whole);
    BOOST_TEST(by(against(39, 1), bolt) == nothing);
    // Their damage: only that.
    BOOST_TEST(by(against(40, frost), bolt) == (Stopped{.effects = 2}));
    BOOST_TEST(by(against(40, frost), bolt, true, 2) == (Stopped{.whole = true, .effects = 2})); // there was nothing else
    BOOST_TEST(by(against(40, 1), bolt) == nothing);
    // Hand of Freedom: the damage goes through, not the slow; a mechanic of the whole spell stops it all.
    BOOST_TEST(by(against(77, 11), bolt) == (Stopped{.effects = 1}));
    BOOST_TEST(by(against(77, 7), bolt) == nothing);
    BOOST_TEST(by(against(77, 12), hammer()).whole);
    BOOST_TEST(by(against(77, 0), bolt) == nothing); // no mechanic is none
    BOOST_TEST(by(against(41, 1), bolt) == whole);
    BOOST_TEST(by(against(41, 4), bolt) == nothing);
    BOOST_TEST(by(against(41, 0), made([](Spell& s) { s.effect = {2, 0, 0}; })) == nothing);
    BOOST_TEST(by(against(38, 33), bolt) == (Stopped{.effects = 1}));
    BOOST_TEST(by(against(38, 12), hammer()) == (Stopped{.whole = true, .effects = 1}));
    BOOST_TEST(by(against(37, 2), bolt) == (Stopped{.effects = 2}));
    // Anti-Magic Shell: the harmful auras of a school, whatever their dispel type.
    auto fever = bolt;
    fever.dispel_type = 3;
    BOOST_TEST(by(against(267, 126), fever) == (Stopped{.effects = 1}));
    BOOST_TEST(by(against(267, 126), fever, false) == nothing);
    BOOST_TEST(by(against(267, 126), made([](Spell& s) { s.effect = {6, 0, 0}; s.effect_aura = {33, 0, 0}; s.school_mask = 1; })) == nothing);
    // The numbered lists: Bladestorm's is known, and is no mask.
    BOOST_TEST(by(against(147, 1733), hammer()).whole);
    BOOST_TEST(by(against(147, 1733), made([](Spell& s) { s.effect = {6, 0, 0}; s.effect_aura = {27, 0, 0}; s.mechanic = 9; })) == nothing);
    BOOST_TEST(by(against(147, 1 << 12), hammer()) == nothing);
    // What is not for this target is not looked at.
    BOOST_TEST(by(against(77, 11), bolt, true, 2) == nothing);
    BOOST_TEST(by(against(39, 127), bolt, true, 4) == nothing); // it has no third effect
    BOOST_TEST(by(against(12, 127), bolt) == nothing);
    for (std::uint16_t kind = 0; kind < 320; ++kind)
        BOOST_TEST(gives_immunity(kind) == (kind == 37 || kind == 38 || kind == 39 || kind == 40 || kind == 41 || kind == 77 || kind == 147 || kind == 267));
}

BOOST_AUTO_TEST_CASE(one_immunity_for_each_effect)
{
    auto bolt = frostbolt();
    auto const slow = against(77, 11);
    auto const damage = against(40, frost);
    std::array const both{Immunity{&slow, 0}, Immunity{&damage, 0}};
    BOOST_TEST(stopped(both, {.spell = bolt}) == (Stopped{.whole = true, .effects = 3}));
    BOOST_TEST(stopped({}, {.spell = bolt}) == nothing);
    // One that wants to be whole or not at all.
    bolt.attributes_ex_d = 0x800;
    BOOST_TEST(by(slow, bolt) == (Stopped{.whole = true, .effects = 3}));
    BOOST_TEST(by(against(77, 7), bolt) == nothing);
}

BOOST_AUTO_TEST_CASE(what_helps)
{
    auto const heal = made([](Spell& s) { s.effect = {10, 0, 0}; s.school_mask = holy; });
    auto const bubble = against(39, 127, 29);
    BOOST_TEST(by(bubble, heal, false) == nothing);
    BOOST_TEST(by(bubble, heal, false, 7, true).whole); // Banish, Cyclone: not even a heal
    // Weakened Soul: no other shield, though it helps.
    auto const shield = made([](Spell& s) { s.effect = {6, 0, 0}; s.effect_aura = {69, 0, 0}; s.mechanic = 19; });
    BOOST_TEST(by(against(77, 19, 19), shield, false, 7, true).whole);
}

BOOST_AUTO_TEST_CASE(what_goes_through)
{
    auto const bubble = against(39, 127, 29);
    auto const with = [](auto&& change) {
        auto spell = frostbolt();
        change(spell);
        return spell;
    };
    auto const forbearance = with([](Spell& s) { s.attributes = attribute::no_immunities; });
    for (auto const& immunity : {bubble, against(40, 127), against(41, 1), against(77, 11), against(38, 33), against(37, 2), against(267, 126)})
        BOOST_TEST(by(immunity, forbearance) == nothing);
    auto const taunt = with([](Spell& s) { s.attributes_ex_b = attribute_ex_b::no_school_immunities; });
    BOOST_TEST(by(bubble, taunt) == nothing);
    BOOST_TEST(by(against(39, 127, 18), taunt, true, 7, true) == nothing); // of who is banished too
    BOOST_TEST(by(against(77, 11), taunt) == (Stopped{.effects = 1}));     // but of the schools alone
    auto const faerie_fire = with([](Spell& s) { s.attributes_ex = 0x10000; });
    BOOST_TEST(by(against(39, 127), faerie_fire) == nothing);
    for (auto const shield : {13, 18, 25, 29})
        BOOST_TEST(by(against(39, 127, static_cast<std::uint8_t>(shield)), faerie_fire).whole);
}

BOOST_AUTO_TEST_CASE(the_damage_alone)
{
    auto const bubble = against(39, 126, 29);
    auto const barrier = against(40, frost);
    std::array const holds{Immunity{&bubble, 0}};
    std::array const barred{Immunity{&barrier, 0}};
    BOOST_TEST(immune_to_damage(holds, frost));
    BOOST_TEST(!immune_to_damage(holds, 1));
    BOOST_TEST(immune_to_damage(barred, frost));
    BOOST_TEST(!immune_to_damage(barred, holy));
    BOOST_TEST(!immune_to_damage({}, 1));
    auto bolt = frostbolt();
    BOOST_TEST(immune_to_damage(holds, frost, &bolt));
    bolt.attributes = attribute::no_immunities;
    BOOST_TEST(!immune_to_damage(holds, frost, &bolt));
    auto const freedom = against(77, 11);
    std::array const free{Immunity{&freedom, 0}};
    BOOST_TEST(!immune_to_damage(free, frost, &bolt));
}

BOOST_AUTO_TEST_CASE(what_goes_away)
{
    auto const purging = [](std::uint16_t aura, std::int32_t what) {
        auto spell = against(aura, what);
        spell.attributes_ex = attribute_ex::immunity_purges;
        return spell;
    };
    auto const bolt = frostbolt();
    BOOST_TEST(rids_of(purging(39, 126), bolt, 1));
    BOOST_TEST(!rids_of(against(39, 126), bolt, 1)); // it keeps new ones out, and leaves what is there
    BOOST_TEST(!rids_of(purging(39, 1), bolt, 1));
    BOOST_TEST(rids_of(purging(77, 11), bolt, 1));
    BOOST_TEST(!rids_of(purging(77, 11), bolt, 2)); // of the effects it has alone
    BOOST_TEST(rids_of(purging(147, 1733), hammer(), 1));
    BOOST_TEST(!rids_of(purging(40, 127), bolt, 1));
    auto stays = bolt;
    stays.attributes = attribute::no_immunities;
    BOOST_TEST(!rids_of(purging(39, 127), stays, 1));

    // A trinket says it is against one mechanic.
    auto const trinket = purging(77, 1);
    for (auto const mechanic : {1, 2, 5, 7, 10, 11, 12, 13, 14, 17, 18, 20, 23, 24, 27, 30})
        BOOST_TEST(rids_of(trinket, made([&](Spell& s) { s.mechanic = static_cast<std::uint8_t>(mechanic); })), "mechanic " << mechanic);
    for (auto const mechanic : {0, 3, 9, 15, 16, 19, 22, 25})
        BOOST_TEST(!rids_of(trinket, made([&](Spell& s) { s.mechanic = static_cast<std::uint8_t>(mechanic); })), "mechanic " << mechanic);
    auto will = trinket; // of the Forsaken: it names the three it is against
    will.effect_aura = {77, 77, 77};
    will.effect_misc_value = {1, 5, 10};
    BOOST_TEST(rids_of(will, made([](Spell& s) { s.mechanic = 5; })));
    BOOST_TEST(!rids_of(will, hammer()));
    // It keeps away what it names, and no more.
    BOOST_TEST(by(trinket, hammer()) == nothing);
}

// The clients' own, when CM_REAL_CLIENT_DATA says where they are.
BOOST_AUTO_TEST_CASE(the_real_ones)
{
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    if (where == nullptr)
    {
        BOOST_TEST_MESSAGE("CM_REAL_CLIENT_DATA is not set: passed over");
        return;
    }
    auto const root = cm::paths::from_utf8(where);
    for (auto const version : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
        BOOST_TEST_CONTEXT(cm::link::to_string(version))
        {
            if (!cm::extract::find_part(root, version, cm::extract::parts::database))
                continue;
            auto client = cm::gamedata::ClientData::open(root, version);
            BOOST_TEST_REQUIRE(client.has_value(), (client ? "" : client.error()));
            auto const data = cm::gamedata::SpellData::read(*client);
            BOOST_TEST_REQUIRE(data.has_value(), (data ? "" : data.error()));
            auto const& spells = data->client;
            auto const all_of = [&](std::uint32_t id) {
                std::vector<Immunity> out;
                auto const* const spell = spells.find(id);
                BOOST_TEST_REQUIRE(spell != nullptr, id);
                for (std::uint8_t i = 0; i < 3; ++i)
                    if (gives_immunity(spell->effect_aura.at(i)))
                        out.push_back({spell, i});
                return out;
            };
            auto const& bolt = *spells.find(116);     // Frostbolt
            auto const& pain = *spells.find(589);     // Shadow Word: Pain
            auto const& strike = *spells.find(1752);  // Sinister Strike
            auto const& pull = *spells.find(355);     // Taunt
            auto const& after = *spells.find(25771);  // Forbearance
            auto const& hold = *spells.find(853);     // Hammer of Justice
            auto const& chill = *spells.find(122);    // Frost Nova
            auto const shield = all_of(642);
            for (auto const* const one : {&bolt, &pain, &strike, &hold, &chill})
            {
                BOOST_TEST(stopped(shield, {.spell = *one}).whole, one->name);
                BOOST_TEST(rids_of(*spells.find(642), *one), one->name);
            }
            BOOST_TEST(stopped(shield, {.spell = after}) == nothing);
            BOOST_TEST(stopped(shield, {.spell = pull}) == nothing);
            BOOST_TEST(!rids_of(*spells.find(642), after));
            BOOST_TEST(fails_when_immune(*spells.find(642)));
            BOOST_TEST(fails_when_immune(*spells.find(17)));
            BOOST_TEST(!fails_when_immune(bolt));
            // Of Protection: what is physical alone.
            BOOST_TEST(stopped(all_of(1022), {.spell = strike}).whole);
            BOOST_TEST(stopped(all_of(1022), {.spell = bolt}) == nothing);
            // Of Freedom: the slow, not the damage; what roots.
            auto const freed = stopped(all_of(1044), {.spell = bolt});
            BOOST_TEST(!freed.whole);
            BOOST_TEST(freed.effects != 0);
            BOOST_TEST(rids_of(*spells.find(1044), chill));
            BOOST_TEST(!rids_of(*spells.find(1044), hold));
            BOOST_TEST(rids_of(*spells.find(1953), hold)); // Blink
            BOOST_TEST(stopped(all_of(6788), {.spell = *spells.find(17), .harmful = false}).whole);
            if (version >= Expansion::tbc)
            {
                BOOST_TEST(rids_of(*spells.find(42292), hold));
                BOOST_TEST(!rids_of(*spells.find(42292), pain));
            }
            if (version >= Expansion::wotlk)
            {
                auto const shell = stopped(all_of(48707), {.spell = bolt});
                BOOST_TEST(!shell.whole); // its damage is for the shield
                BOOST_TEST(shell.effects != 0);
                BOOST_TEST(stopped(all_of(48707), {.spell = *spells.find(55095)}).whole); // Frost Fever: a disease
                BOOST_TEST(!rids_of(*spells.find(48707), pain));
                BOOST_TEST(stopped(all_of(46924), {.spell = hold}).whole);
                BOOST_TEST(rids_of(*spells.find(46924), chill));
            }
        }
}

BOOST_AUTO_TEST_SUITE_END()
