// SPDX-License-Identifier: MIT
// What holds less and less: the groups of the real spells, the lengths official ones had, and when all is forgotten.
#include "game/spells/Diminishing.h"
#include "gamedata/ClientData.h"
#include "gamedata/SpellTables.h"

#include "SomeSpells.h"
#include "extract/manifest/Manifest.h"

#include <cm/paths/Paths.h>

#include <boost/test/unit_test.hpp>

#include <array>
#include <cstdlib>
#include <initializer_list>
#include <utility>

using namespace cm::spells;
using cm::gamedata::Spell;
using cm::link::Expansion;
using cm::spells::test::made;
using Group = DiminishingGroup;

namespace
{

constexpr std::array versions{Expansion::classic, Expansion::tbc, Expansion::wotlk};

Spell holding(std::uint8_t mechanic, std::uint16_t aura = 12)
{
    return made([&](Spell& spell) {
        spell.effect = {6, 0, 0};
        spell.effect_aura = {aura, 0, 0};
        spell.mechanic = mechanic;
    });
}
Spell of_family(std::uint8_t family, std::array<std::uint32_t, 3> bits, std::uint8_t mechanic = 0, std::uint32_t icon = 0, std::uint16_t aura = 12)
{
    auto spell = holding(mechanic, aura);
    spell.spell_class_set = family;
    spell.spell_class_mask = bits;
    spell.spell_icon = icon;
    return spell;
}

} // namespace

BOOST_AUTO_TEST_SUITE(diminishing)

BOOST_AUTO_TEST_CASE(by_mechanic)
{
    struct Expected
    {
        std::uint8_t mechanic;
        std::array<Group, 3> groups;
    };
    constexpr std::array all{
        Expected{1, {Group::charm, Group::charm, Group::fear}},
        Expected{2, {Group::none, Group::none, Group::none}},
        Expected{3, {Group::disarm, Group::disarm, Group::disarm}},
        Expected{5, {Group::fear, Group::fear, Group::fear}},
        Expected{7, {Group::root, Group::root, Group::root}},
        Expected{9, {Group::silence, Group::none, Group::silence}},
        Expected{10, {Group::sleep, Group::sleep, Group::sleep}},
        Expected{11, {Group::none, Group::none, Group::none}},
        Expected{12, {Group::stun, Group::stun, Group::stun}},
        Expected{13, {Group::frozen, Group::frozen, Group::sleep}},
        Expected{14, {Group::incapacitated, Group::incapacitated, Group::incapacitated}},
        Expected{17, {Group::polymorph, Group::incapacitated, Group::incapacitated}},
        Expected{18, {Group::banish, Group::banish, Group::banish}},
        Expected{24, {Group::horror, Group::horror, Group::horror}},
        Expected{30, {Group::incapacitated, Group::incapacitated, Group::incapacitated}},
    };
    for (auto const& one : all)
        for (std::size_t i = 0; i < versions.size(); ++i)
            BOOST_TEST_CONTEXT("mechanic " << static_cast<int>(one.mechanic) << ", version " << i)
            {
                BOOST_TEST((diminishing_group(versions[i], holding(one.mechanic), false) == one.groups[i]));
                // The same said by an effect alone.
                auto by_effect = holding(0);
                by_effect.effect_mechanic[0] = one.mechanic;
                BOOST_TEST((diminishing_group(versions[i], by_effect, false) == one.groups[i]));
            }
    for (auto const version : versions)
    {
        BOOST_TEST((diminishing_group(version, holding(12), true) == Group::chance_stun));
        BOOST_TEST((diminishing_group(version, holding(7), true) == Group::chance_root));
        BOOST_TEST((diminishing_group(version, holding(5), true) == Group::fear));
        auto interrupts = holding(12);
        interrupts.effect_aura = {}; // no aura: nothing to last
        BOOST_TEST((diminishing_group(version, interrupts, false) == Group::none));
    }
    BOOST_TEST((diminishing_group(Expansion::wotlk, holding(0, 11), false) == Group::taunt));
    BOOST_TEST((diminishing_group(Expansion::tbc, holding(0, 11), false) == Group::none));
}

BOOST_AUTO_TEST_CASE(those_that_differ)
{
    auto const is = [](Spell const& spell, Group classic, Group tbc, Group wotlk) {
        BOOST_TEST((diminishing_group(Expansion::classic, spell, false) == classic));
        BOOST_TEST((diminishing_group(Expansion::tbc, spell, false) == tbc));
        BOOST_TEST((diminishing_group(Expansion::wotlk, spell, false) == wotlk));
    };
    is(of_family(4, {0x1000000}, 12), Group::stun, Group::stun, Group::none);                 // the stun of Charge
    is(of_family(4, {0x2}, 11, 23, 33), Group::none, Group::limited, Group::limited);         // Hamstring
    is(of_family(8, {0x200000}, 12), Group::kidney_shot, Group::kidney_shot, Group::stun);    // Kidney Shot
    is(of_family(8, {0x400}, 12), Group::stun, Group::stun, Group::ambush);                   // Cheap Shot
    is(of_family(8, {0x1000000}, 2, 48, 5), Group::blind, Group::blind, Group::fear);         // Blind
    is(of_family(9, {0x8}, 13, 180), Group::frozen, Group::frozen, Group::incapacitated);     // Freezing Trap
    is(of_family(9, {0, 0x1000}, 10, 1721), Group::sleep, Group::sleep, Group::incapacitated); // Wyvern Sting
    is(of_family(9, {0, 0x1000}, 0, 1721, 3), Group::none, Group::none, Group::none);         // what it does after the sleep
    is(of_family(9, {0x40000}, 0, 132, 5), Group::none, Group::scatter, Group::scatter);      // Scatter Shot
    is(of_family(3, {0x800000}, 0, 1548, 5), Group::none, Group::dragons_breath, Group::scatter);
    is(of_family(7, {0, 0x20}, 18, 174), Group::banish, Group::blind, Group::cyclone);
    is(of_family(5, {0x40000000}, 1), Group::charm, Group::fear, Group::fear);                // Seduction
    is(of_family(1, {}, 12), Group::stun, Group::none, Group::none);                          // a costume
    is(of_family(6, {0x40000000}, 20, 27), Group::none, Group::none, Group::incapacitated);   // Shackle Undead
    is(of_family(15, {}, 13, 2797), Group::frozen, Group::frozen, Group::incapacitated);      // Hungering Cold
    BOOST_TEST((diminishing_group(Expansion::classic, of_family(5, {0x80000000}, 5, 98, 7), false) == Group::warlock_fear));
}

BOOST_AUTO_TEST_CASE(on_creatures)
{
    auto const wears = [](Expansion version) {
        std::vector<Group> out;
        for (int i = 0; i <= static_cast<int>(Group::taunt); ++i)
            if (wears_out(version, static_cast<Group>(i), false))
                out.push_back(static_cast<Group>(i));
        return out;
    };
    std::vector<Group> const all{Group::stun, Group::chance_stun, Group::kidney_shot, Group::blind, Group::cyclone, Group::taunt};
    std::vector<Group> const late{Group::stun, Group::chance_stun, Group::kidney_shot, Group::cyclone, Group::taunt};
    BOOST_TEST((wears(Expansion::classic) == all));
    BOOST_TEST((wears(Expansion::tbc) == all));
    BOOST_TEST((wears(Expansion::wotlk) == late));
    for (auto const version : versions)
    {
        BOOST_TEST(wears_out(version, Group::fear, true));
        BOOST_TEST(!wears_out(version, Group::limited, true));
        BOOST_TEST(!wears_out(version, Group::none, true));
    }
}

BOOST_AUTO_TEST_CASE(how_long)
{
    auto const held = [](Expansion version, Spell const& spell, std::uint32_t ms, std::uint8_t before, bool players = true, float shortened = 0) {
        return held_ms(version, spell, diminishing_group(version, spell, false), {.ms = ms, .before = before, .between_players = players, .shortened = shortened});
    };
    auto const fear = holding(5, 7);
    auto const stun = holding(12);
    for (auto const version : versions)
    {
        BOOST_TEST(held(version, stun, 6000, 0) == 6000U);
        BOOST_TEST(held(version, stun, 6000, 1) == 3000U);
        BOOST_TEST(held(version, stun, 6000, 2, false) == 1500U); // on a creature too
        BOOST_TEST(held(version, stun, 6000, 3) == 0U);
        BOOST_TEST(held(version, stun, 6000, 200) == 0U);
        BOOST_TEST(held(version, fear, 20000, 2, false) == 20000U);
    }
    BOOST_TEST(held(Expansion::classic, fear, 20000, 0) == 20000U);
    BOOST_TEST(held(Expansion::classic, fear, 20000, 1) == 10000U);
    for (auto const version : {Expansion::tbc, Expansion::wotlk})
    {
        BOOST_TEST(held(version, fear, 20000, 0) == 10000U);
        BOOST_TEST(held(version, fear, 20000, 1) == 5000U);
        BOOST_TEST(held(version, fear, 20000, 2) == 2500U);
        BOOST_TEST(held(version, fear, 20000, 0, true, 30) == 7000U); // the limit first: seen 172 times
        BOOST_TEST(held(version, fear, 20000, 1, true, 30) == 3500U); // 63 times
        BOOST_TEST(held(version, of_family(4, {0x2}, 11, 23, 33), 15000, 3) == 10000U); // Hamstring: never less
    }
    auto const wotlk = [&](Spell const& spell, std::uint32_t ms, std::uint8_t before = 0) { return held(Expansion::wotlk, spell, ms, before); };
    BOOST_TEST(wotlk(of_family(10, {0x4}, 14), 60000) == 6000U);             // Repentance
    BOOST_TEST(wotlk(of_family(10, {0x4}, 14), 60000, 1) == 3000U);
    BOOST_TEST(wotlk(of_family(9, {}, 10, 1721), 30000) == 6000U);           // Wyvern Sting
    BOOST_TEST(wotlk(holding(18), 30000) == 6000U);                          // Banish
    BOOST_TEST(wotlk(of_family(7, {0x400}, 0, 109, 101), 300000) == 40000U); // Faerie Fire
    BOOST_TEST(wotlk(holding(9, 27), 15000) == 15000U);                      // no limit
    BOOST_TEST(held(Expansion::tbc, holding(18), 20000, 0) == 10000U);
    // Taunts, 3.3: 3.000, 1.950, 1.267, 0.823 s.
    auto const taunt = holding(0, 11);
    constexpr std::array<std::uint32_t, 5> lengths{3000, 1950, 1267, 823, 0};
    for (std::uint8_t i = 0; i < lengths.size(); ++i)
        BOOST_TEST(held(Expansion::wotlk, taunt, 3000, i, false) == lengths[i]);
    BOOST_TEST(held(Expansion::tbc, taunt, 3000, 4, false) == 3000U);
    // As the realm has it.
    BOOST_TEST(held_ms(Expansion::wotlk, fear, Group::fear, {.ms = 20000, .between_players = true}, {.most_ms = 8000}) == 8000U);
    BOOST_TEST(held(Expansion::wotlk, fear, 20000, 0, true, 150) == 0U);
}

BOOST_AUTO_TEST_CASE(whole_half_quarter_immune_and_again)
{
    Diminishing unit;
    std::uint64_t now = 1'000'000;
    BOOST_TEST(unit.before(Group::fear, now) == 0);
    for (std::uint8_t i = 0; i < 3; ++i)
    {
        BOOST_TEST(unit.before(Group::fear, now) == i);
        unit.began(Group::fear, now);
        now += 10000;
        unit.ended(Group::fear, now);
        now += 1000;
    }
    BOOST_TEST(unit.before(Group::fear, now) == 3);
    BOOST_TEST(unit.before(Group::stun, now) == 0); // the others: nothing
    auto const end = now - 1000;
    BOOST_TEST(unit.before(Group::fear, end + 14999) == 3); // refused meanwhile: it changes nothing
    BOOST_TEST(unit.before(Group::fear, end + 15000) == 0);
    unit.began(Group::fear, end + 15000);
    BOOST_TEST(unit.before(Group::fear, end + 15000) == 1);
}

BOOST_AUTO_TEST_CASE(from_the_end_of_the_last)
{
    Diminishing unit;
    unit.began(Group::root, 0);
    BOOST_TEST(unit.before(Group::root, 60000) == 1); // it still holds
    unit.began(Group::root, 60000);                   // over the first
    unit.ended(Group::root, 60000);
    BOOST_TEST(unit.before(Group::root, 90000) == 2);
    unit.ended(Group::root, 90000);
    BOOST_TEST(unit.before(Group::root, 104999) == 2);
    BOOST_TEST(unit.before(Group::root, 105000) == 0);
    BOOST_TEST(!unit.empty());
    unit.clean(105000);
    BOOST_TEST(unit.empty());
    unit.ended(Group::root, 105000); // of one before it was asked
    unit.began(Group::limited, 0);
    unit.began(Group::none, 0);
    BOOST_TEST(unit.empty());
    for (int i = 0; i < 600; ++i)
        unit.began(Group::stun, 0);
    BOOST_TEST(unit.before(Group::stun, 0) == 255);
}

// On the real client's too if CM_REAL_CLIENT_DATA says where they are.
BOOST_AUTO_TEST_CASE(real_ones)
{
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    if (where == nullptr)
    {
        BOOST_TEST_MESSAGE("CM_REAL_CLIENT_DATA is not set: passed over");
        return;
    }
    auto const root = cm::paths::from_utf8(where);
    using List = std::initializer_list<std::pair<std::uint32_t, Group>>;
    auto const look = [&](Expansion version, List chosen, List by_chance) {
        if (!cm::extract::find_part(root, version, cm::extract::parts::database))
            return;
        auto client = cm::gamedata::ClientData::open(root, version);
        BOOST_TEST_REQUIRE(client.has_value(), (client ? "" : client.error()));
        auto const data = cm::gamedata::SpellData::read(*client);
        BOOST_TEST_REQUIRE(data.has_value(), (data ? "" : data.error()));
        for (bool const chance : {false, true})
            for (auto const& [id, group] : chance ? by_chance : chosen)
            {
                auto const* const spell = data->find(id);
                BOOST_TEST_REQUIRE(spell != nullptr);
                BOOST_TEST((diminishing_group(version, *spell, chance) == group), spell->name << " " << id);
            }
    };
    look(Expansion::classic,
        {{118, Group::polymorph}, {122, Group::root}, {339, Group::root}, {408, Group::kidney_shot}, {676, Group::disarm}, {710, Group::banish}, {853, Group::stun},
            {1776, Group::incapacitated}, {1833, Group::stun}, {2070, Group::incapacitated}, {2094, Group::blind}, {2637, Group::sleep}, {3355, Group::frozen},
            {5246, Group::fear}, {5484, Group::warlock_fear}, {5782, Group::warlock_fear}, {6358, Group::charm}, {6789, Group::horror}, {7922, Group::stun},
            {8122, Group::fear}, {9005, Group::stun}, {12809, Group::stun}, {15487, Group::silence}, {19386, Group::sleep}, {20066, Group::incapacitated},
            {116, Group::none}, {133, Group::none}, {355, Group::none}, {1715, Group::none}},
        {{12355, Group::chance_stun}, {19185, Group::chance_root}});
    look(Expansion::tbc,
        {{118, Group::incapacitated}, {339, Group::root}, {408, Group::kidney_shot}, {1715, Group::limited}, {1776, Group::incapacitated},
            {2070, Group::incapacitated}, {2094, Group::blind}, {33786, Group::blind}, {5782, Group::fear}, {5484, Group::fear}, {8122, Group::fear}, {6358, Group::fear}, {7922, Group::stun},
            {12809, Group::stun}, {19503, Group::scatter}, {31661, Group::dragons_breath}, {15487, Group::none}, {34490, Group::none}, {30283, Group::stun},
            {45334, Group::none}, {10326, Group::fear}, {22570, Group::incapacitated}, {6789, Group::horror}, {116, Group::none}, {7870, Group::none}},
        {{12355, Group::chance_stun}, {24394, Group::stun}, {339, Group::root}, {19185, Group::chance_root}});
    look(Expansion::wotlk,
        {{118, Group::incapacitated}, {122, Group::root}, {339, Group::root}, {33395, Group::root}, {408, Group::stun}, {853, Group::stun}, {20253, Group::stun},
            {46968, Group::stun}, {44572, Group::stun}, {12809, Group::stun}, {30283, Group::stun}, {22570, Group::stun}, {7922, Group::none}, {45334, Group::none},
            {1833, Group::ambush}, {9005, Group::ambush}, {5782, Group::fear}, {5484, Group::fear}, {8122, Group::fear}, {5246, Group::fear}, {2094, Group::fear},
            {6358, Group::fear}, {605, Group::fear}, {2070, Group::incapacitated}, {1776, Group::incapacitated}, {20066, Group::incapacitated},
            {3355, Group::incapacitated}, {60210, Group::incapacitated}, {19386, Group::incapacitated}, {51514, Group::incapacitated}, {51209, Group::incapacitated},
            {24131, Group::none}, {19503, Group::scatter}, {31661, Group::scatter}, {6789, Group::horror}, {64044, Group::horror}, {15487, Group::silence},
            {47476, Group::silence}, {1330, Group::silence}, {34490, Group::silence}, {676, Group::disarm}, {51722, Group::disarm}, {64346, Group::disarm},
            {64058, Group::disarm}, {33786, Group::cyclone}, {710, Group::banish}, {2637, Group::sleep}, {355, Group::taunt}, {49560, Group::taunt},
            {1715, Group::limited}, {3409, Group::limited}, {770, Group::limited}, {1714, Group::limited}, {116, Group::none}, {133, Group::none}},
        {{12355, Group::chance_stun}, {12798, Group::chance_stun}, {12494, Group::chance_root}, {55080, Group::chance_root}, {19185, Group::chance_root}});
}

BOOST_AUTO_TEST_SUITE_END()
