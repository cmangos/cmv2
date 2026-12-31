// SPDX-License-Identifier: MIT
// Real auras with charges of the real clients, put and used up, when CM_REAL_CLIENT_DATA says where cm_extract wrote them; and of all those of each client that
// change the spells of a class, how many are counted.
#include "map/tests/SpellsPlay.h"

#include "extract/manifest/Manifest.h"
#include "game/spells/Charges.h"
#include "map/world/Charges.h"
#include "map/world/Situation.h"

#include <cm/paths/Paths.h>

#include <cstdlib>

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;

namespace
{

std::shared_ptr<Tables const> real_tables(Expansion version)
{
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    if (where == nullptr || !extract::find_part(paths::from_utf8(where), version, extract::parts::database))
    {
        BOOST_TEST_MESSAGE("CM_REAL_CLIENT_DATA is not set: passed over");
        return nullptr;
    }
    auto tables = Tables::read(paths::from_utf8(where));
    BOOST_TEST_REQUIRE(tables->magic(version) != nullptr, tables->why_not(version));
    return tables;
}

constexpr std::uint8_t mage = 8;
constexpr std::uint8_t druid = 11;
constexpr std::uint32_t presence_of_mind = 12043;
constexpr std::uint32_t clearcasting = 12536; // a mage's
constexpr std::uint32_t frostbolt = 116;
constexpr std::uint32_t natures_swiftness = 17116;
constexpr std::uint32_t healing_touch = 5185;
constexpr std::uint32_t rejuvenation = 774;

} // namespace

BOOST_AUTO_TEST_SUITE(real_charges)

BOOST_DATA_TEST_CASE(a_mage_and_a_druid, each_version, version)
{
    auto const tables = real_tables(version);
    if (!tables)
        return;
    Play play{version};
    play.shared_tables = std::const_pointer_cast<Tables>(tables);
    play.open();
    play.enter(1, mage, {presence_of_mind, frostbolt}, 60);
    play.enter(2, druid, {natures_swiftness, healing_touch, rejuvenation}, 60, home_x + 5);
    play.turn(2);
    auto const has = [&](Guid who, std::uint32_t spell) { return world::has_aura(play.map(who), play.entity(who), spell); };
    for (Guid const one : {1, 2})
        for (auto const field : {Field::UNIT_FIELD_MAXPOWER1, Field::UNIT_FIELD_POWER1})
            play.map(one).set(play.entity(one), field, 5000, {});

    // Nature's Swiftness: not for what is instant by itself.
    play.cast(2, natures_swiftness);
    BOOST_TEST(play.refused(2) == -1);
    BOOST_TEST_REQUIRE(has(2, natures_swiftness));
    play.cast(2, rejuvenation, 2);
    BOOST_TEST(has(2, natures_swiftness));
    play.wait(1600ms);
    play.told.clear();
    play.cast(2, healing_touch, 2);
    BOOST_TEST(play.heard(2, Opcode::SMSG_SPELL_GO).size() == 1U, "refused: " << play.refused(2));
    BOOST_TEST(!has(2, natures_swiftness));
    BOOST_TEST(play.heard(2, Opcode::SMSG_COOLDOWN_EVENT).size() == 1U);
    play.wait(1600ms);
    play.told.clear();
    play.cast(2, healing_touch, 2);
    BOOST_TEST(play.heard(2, Opcode::SMSG_SPELL_GO).empty());

    // Presence of Mind and Clearcasting, for what they do to the numbers of a Frostbolt, that needs an enemy.
    play.cast(1, presence_of_mind);
    BOOST_TEST(play.refused(1) == -1);
    BOOST_TEST_REQUIRE(has(1, presence_of_mind));
    auto& m = play.map(1);
    world::cast_by_itself(m, play.entity(1), clearcasting);
    BOOST_TEST_REQUIRE(has(1, clearcasting));
    auto const& bolt = *world::spell_of(m, frostbolt);
    auto const how = world::caster_of(m, play.entity(1), bolt);
    auto const powers = world::powers_of(m, play.entity(1));
    auto const& data = tables->magic(version)->spells;
    BOOST_TEST(spells::cast_time(data, bolt, how) == 0U);
    BOOST_TEST(spells::cost(data, bolt, how, powers).amount == 0U);
    BOOST_TEST(spells::used_up(data, bolt, how, powers, {}).size() == 2U);
    BOOST_TEST(spells::used_up(data, bolt, how, powers, {.cast_ms = 1500}).size() == 1U); // it began before the presence came
}

// Of a Missile Barrage and a Clearcasting that came after it, the same Arcane Missiles take the first alone, as the official servers do.
BOOST_AUTO_TEST_CASE(two_that_make_it_free)
{
    client::VersionOf const scope{Expansion::wotlk};
    auto const tables = real_tables(Expansion::wotlk);
    if (!tables)
        return;
    auto const& magic = *tables->magic(Expansion::wotlk);
    constexpr std::uint32_t missile_barrage = 44401;
    constexpr std::uint32_t arcane_missiles = 5143;
    spells::Modifiers all{Expansion::wotlk, 3};
    for (auto const& [number, spell] : {std::pair{1U, missile_barrage}, std::pair{2U, clearcasting}, std::pair{3U, presence_of_mind}})
    {
        auto const& aura = *magic.spells.find(spell);
        BOOST_TEST(spells::spent_by_casts(aura));
        for (std::size_t i = 0; i < 3; ++i)
            if (aura.effect_aura.at(i) == 107 || aura.effect_aura.at(i) == 108)
                all.add(static_cast<spells::Op>(aura.effect_misc_value.at(i)), aura.effect_aura.at(i) == 108, magic.masks.of(aura, i), aura.effect_base_points.at(i) + 1, number);
    }
    spells::Caster const mage_80{.level = 80, .modifiers = &all};
    spells::Powers powers;
    powers.base_mana = 3000;
    auto const used = spells::used_up(magic.spells, *magic.spells.find(arcane_missiles), mage_80, powers, {});
    BOOST_TEST(used == std::vector<std::uint32_t>{1}, boost::test_tools::per_element());
}

BOOST_DATA_TEST_CASE(how_many_are_counted, each_version, version)
{
    auto const tables = real_tables(version);
    if (!tables)
        return;
    int counted = 0;
    int others = 0;
    for (auto const& row : tables->magic(version)->spells.client.rows())
    {
        auto const& spell = *tables->magic(version)->spells.find(row.id);
        if (spell.spell_class_set == 0 || spells::is_passive(spell) || spell.proc_charges == 0 || (!spells::has_aura(spell, 107) && !spells::has_aura(spell, 108) && !spells::has_aura(spell, 87)))
            continue;
        auto const why = world::why_never_spent(spell, version, tables.get());
        ++(why.empty() ? counted : others);
        if (!why.empty())
            BOOST_TEST_MESSAGE("    " << spell.id << " " << spell.name << ": " << why);
        // Never by both.
        if (spells::spent_by_casts(spell))
            BOOST_TEST(tables->procs(version)->of(spell.id).empty(), spell.id << " " << spell.name);
    }
    BOOST_TEST_MESSAGE("  " << link::to_string(version) << ": " << counted << " auras with charges are counted, " << others << " are not");
    BOOST_TEST(counted > 15);
}

BOOST_AUTO_TEST_SUITE_END()
