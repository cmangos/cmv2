// SPDX-License-Identifier: MIT
// Which auras with charges a cast used up.
#include "game/spells/Charges.h"
#include "game/spells/Attributes.h"
#include "game/spells/tests/SomeSpells.h"

#include <boost/test/unit_test.hpp>

using namespace cm::spells;
using cm::link::Expansion;
using cm::spells::test::made;

namespace
{

using Ids = std::vector<std::uint32_t>;
constexpr std::uint8_t mage = 3;
constexpr ClassMask fire{1, 0, 0};
constexpr ClassMask arcane{2, 0, 0};

struct Bench
{
    cm::gamedata::SpellData data = test::some_data();
    Modifiers talents{Expansion::wotlk, mage};
    Caster caster{.level = 80};
    // A cast of three seconds, for 100 of mana.
    cm::gamedata::Spell bolt = made([](auto& s) {
        s.id = 1;
        s.casting_time_index = 14;
        s.mana_cost = 100;
        s.spell_class_set = mage;
        s.spell_class_mask = fire;
    });

    [[nodiscard]] Ids used(cm::gamedata::Spell const& spell, Departure const& departure = {})
    {
        caster.modifiers = &talents;
        return used_up(data, spell, caster, {}, departure);
    }
};

} // namespace

BOOST_AUTO_TEST_SUITE(charges_that_casts_use_up)

BOOST_AUTO_TEST_CASE(whose_charges_they_are)
{
    auto const aura = [](std::uint16_t kind, std::uint32_t charges, std::uint16_t stacks = 0) {
        return made([&](auto& s) { s.effect_aura[0] = kind; s.proc_charges = charges; s.cumulative_aura = stacks; });
    };
    BOOST_TEST(spent_by_casts(aura(107, 1)));
    BOOST_TEST(spent_by_casts(aura(108, 3, 1)));
    BOOST_TEST(!spent_by_casts(aura(108, 0)));
    BOOST_TEST(!spent_by_casts(aura(108, 1, 5)));
    BOOST_TEST(!spent_by_casts(aura(43, 3)));
}

BOOST_AUTO_TEST_CASE(one_that_came_to_something)
{
    Bench bench;
    BOOST_TEST(bench.used(bench.bolt).empty());
    bench.talents.add(Op::cost, true, fire, -10); // a talent: no charge
    bench.talents.add(Op::cost, true, fire, -100, 7);
    bench.talents.add(Op::critical_chance, false, fire, 25, 7);
    bench.talents.add(Op::cost, true, arcane, -100, 8);
    BOOST_TEST(bench.used(bench.bolt) == Ids{7}, boost::test_tools::per_element()); // once, for its two operations
    auto other = bench.bolt;
    other.spell_class_mask = {4, 0, 0};
    BOOST_TEST(bench.used(other).empty());
    other = bench.bolt;
    other.spell_class_set = 4;
    BOOST_TEST(bench.used(other).empty());
    other = bench.bolt;
    other.attributes_ex_c = attribute_ex_c::no_modifiers;
    BOOST_TEST(bench.used(other).empty());
}

BOOST_AUTO_TEST_CASE(one_that_had_nothing_to_change)
{
    Bench bench;
    bench.talents.add(Op::cost, true, fire, -100, 7);
    bench.talents.add(Op::cast_time, true, fire, -100, 8);
    bench.talents.add(Op::recovery, true, fire, -100, 9);
    bench.talents.add(Op::global_recovery, true, fire, -10, 10);
    BOOST_TEST(bench.used(bench.bolt) == (Ids{7, 8}), boost::test_tools::per_element());
    BOOST_TEST(bench.used(bench.bolt, {.paid = false}) == Ids{8}, boost::test_tools::per_element());
    auto other = bench.bolt;
    other.mana_cost = 0;
    other.casting_time_index = 1;
    other.recovery_time = 6000;
    other.start_recovery_time = 1500;
    BOOST_TEST(bench.used(other) == (Ids{9, 10}), boost::test_tools::per_element());
    other.recovery_time = 0;
    other.start_recovery_time = 0;
    other.rune_cost = 221;
    other.power_type = power::rune;
    BOOST_TEST(bench.used(other) == Ids{7}, boost::test_tools::per_element());
}

BOOST_AUTO_TEST_CASE(what_is_down_to_nothing_needs_no_other)
{
    Bench bench;
    bench.talents.add(Op::cost, true, fire, -100, 9); // put later, it came first here
    bench.talents.add(Op::cost, true, fire, -100, 7);
    BOOST_TEST(bench.used(bench.bolt) == Ids{7}, boost::test_tools::per_element());
    bench.talents.add(Op::duration, false, fire, -500, 9); // it does something else too
    BOOST_TEST(bench.used(bench.bolt) == (Ids{7, 9}), boost::test_tools::per_element());

    Bench parts;
    parts.talents.add(Op::cost, true, fire, -40, 1); // two bits, or two parts: they are added up
    parts.talents.add(Op::cost, false, fire, -30, 2);
    parts.talents.add(Op::cost, true, fire, -60, 3);
    parts.talents.add(Op::cost, true, fire, -60, 4);
    BOOST_TEST(parts.used(parts.bolt) == (Ids{1, 2, 3}), boost::test_tools::per_element());
    parts.talents.add(Op::cost, true, fire, -100); // free without any of them
    BOOST_TEST(parts.used(parts.bolt).empty());
}

// What the client counts twice, for two bits, is so counted here.
BOOST_AUTO_TEST_CASE(two_bits)
{
    Bench bench;
    bench.bolt.spell_class_mask = {3, 0, 0};
    bench.talents.add(Op::cost, true, {3, 0, 0}, -50, 1);
    bench.talents.add(Op::cost, true, {3, 0, 0}, -50, 2);
    BOOST_TEST(bench.used(bench.bolt) == Ids{1}, boost::test_tools::per_element());
    // The same without it, for all else.
    BOOST_TEST(bench.talents.without(1).apply(bench.bolt, Op::cost, 100) == 0);
    BOOST_TEST(bench.talents.without(1).without(2).apply(bench.bolt, Op::cost, 100) == 100);
    BOOST_TEST(!bench.talents.without(1).without(2).counts_some());
}

BOOST_AUTO_TEST_CASE(one_that_came_while_it_was_cast)
{
    Bench bench;
    bench.talents.add(Op::cast_time, true, fire, -100, 7);
    BOOST_TEST(bench.used(bench.bolt, {.cast_ms = 0}) == Ids{7}, boost::test_tools::per_element());
    BOOST_TEST(bench.used(bench.bolt, {.cast_ms = 3000}).empty());
    Bench shorter;
    shorter.talents.add(Op::cast_time, false, fire, -500, 7);
    BOOST_TEST(shorter.used(shorter.bolt, {.cast_ms = 2500}) == Ids{7}, boost::test_tools::per_element());
    BOOST_TEST(shorter.used(shorter.bolt, {.cast_ms = 3000}).empty());
    shorter.caster.cast_speed = 0.8F; // some haste came or went meanwhile
    BOOST_TEST(shorter.used(shorter.bolt, {.cast_ms = 2100}) == Ids{7}, boost::test_tools::per_element());
}

BOOST_AUTO_TEST_CASE(those_the_client_says_nothing_of)
{
    auto data = test::some_data(Expansion::tbc);
    auto const quiet = made([](auto& s) { s.id = 10; s.name = "Trance"; s.effect_aura[0] = 108; });
    auto const other = made([](auto& s) { s.id = 11; s.effect_aura[0] = 108; });
    data.client = cm::gamedata::Table<cm::gamedata::Spell>{{quiet, other}};
    ProcNotes notes{Expansion::tbc};
    BOOST_TEST_REQUIRE(notes.add("tbc 10 0 charges=1\nwotlk 11 0 charges=1\ntbc 12 0 charges=1").has_value());
    BOOST_TEST(!notes.add("tbc 10 0 charges=0").has_value());
    give_charges(data, notes);
    BOOST_TEST(data.find(10)->proc_charges == 1U);
    BOOST_TEST(data.find(10)->name == "Trance");
    BOOST_TEST(data.client.find(10)->proc_charges == 0U); // its clients are shown none
    BOOST_TEST(data.find(11)->proc_charges == 0U);
    BOOST_TEST(data.corrected.rows().size() == 1U);
}

// No event spends the charges of one that casts spend, whatever else it does.
BOOST_AUTO_TEST_CASE(no_event_does)
{
    auto data = test::some_data();
    auto const aura = [](std::uint32_t id, std::uint16_t first) {
        return made([&](auto& s) { s.id = id; s.effect_aura = {first, 87, 0}; s.effect = {6, 6, 0}; s.proc_charges = 3; s.proc_type_mask = 0x10; s.proc_chance = 100; });
    };
    data.client = cm::gamedata::Table<cm::gamedata::Spell>{{aura(1, 107), aura(2, 29)}};
    ProcTable const table{data, ClassMasks{Expansion::wotlk}, ProcNotes{Expansion::wotlk}};
    BOOST_TEST(table.of(1).empty());
    BOOST_TEST(!table.of(2).empty());
}

BOOST_AUTO_TEST_SUITE_END()
