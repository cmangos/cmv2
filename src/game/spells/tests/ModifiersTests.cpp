// SPDX-License-Identifier: MIT
#include "game/spells/Modifiers.h"
#include "game/spells/CastResult.h"
#include "game/spells/tests/SomeSpells.h"

#include <boost/test/unit_test.hpp>

using namespace cm::spells;
using cm::link::Expansion;
using cm::spells::test::made;

BOOST_AUTO_TEST_SUITE(modifiers)

BOOST_AUTO_TEST_CASE(they_are_added_bit_by_bit)
{
    Modifiers all{3};
    auto const first = all.add(Expansion::tbc, Op::cast_time, false, {0x21, 0, 0}, -500);
    BOOST_TEST_REQUIRE(first.size() == 2U);
    BOOST_TEST((first[0] == Modifiers::Total{0, 10, false, -500}));
    BOOST_TEST((first[1] == Modifiers::Total{5, 10, false, -500}));
    auto const second = all.add(Expansion::tbc, Op::cast_time, false, {0x20, 0, 0}, -100);
    BOOST_TEST_REQUIRE(second.size() == 1U);
    BOOST_TEST(second[0].value == -600); // the client is told what it comes to
    all.add(Expansion::tbc, Op::cast_time, true, {0x20, 0, 0}, -10);

    auto const fire = made([](auto& s) { s.spell_class_set = 3; s.spell_class_mask = {0x20, 0, 0}; });
    BOOST_TEST(all.apply(fire, Op::cast_time, 3500) == 2610);
    BOOST_TEST(all.apply(fire, Op::cost, 3500) == 3500);
    // Gone, it leaves nothing: its total is told as 0.
    BOOST_TEST(all.add(Expansion::tbc, Op::cast_time, true, {0x20, 0, 0}, 10).at(0).value == 0);
    all.add(Expansion::tbc, Op::cast_time, false, {0x20, 0, 0}, 600);
    all.add(Expansion::tbc, Op::cast_time, false, {0x01, 0, 0}, 500);
    BOOST_TEST(all.totals().empty());
    BOOST_TEST(all.sum(fire, Op::cast_time).nothing());
}

// A spell with two bits of one modifier has it twice, as the client counts.
BOOST_AUTO_TEST_CASE(two_bits_count_twice)
{
    Modifiers all{9};
    all.add(Expansion::tbc, Op::range, false, {0x3, 0, 0}, 2);
    auto const shot = made([](auto& s) { s.spell_class_set = 9; s.spell_class_mask = {0x3, 0, 0}; });
    BOOST_TEST(all.apply(shot, Op::range, 35.0) == 39.0);
}

BOOST_AUTO_TEST_CASE(whom_they_do_not_touch)
{
    Modifiers all{3};
    all.add(Expansion::wotlk, Op::cost, true, {1, 0, 0x80000000}, -300);
    auto const mine = made([](auto& s) { s.spell_class_set = 3; s.spell_class_mask = {0, 0, 0x80000000}; });
    BOOST_TEST(all.apply(mine, Op::cost, 100) == 0); // never below nothing
    auto other = mine;
    other.spell_class_set = 4;
    BOOST_TEST(all.apply(other, Op::cost, 100) == 100);
    other = mine;
    other.attributes_ex_c = attribute_ex_c::no_modifiers;
    BOOST_TEST(all.apply(other, Op::cost, 100) == 100);
    other = mine;
    other.spell_class_mask = {2, 0, 0};
    BOOST_TEST(all.apply(other, Op::cost, 100) == 100);
    BOOST_TEST(all.apply(mine, Op::cost, INT32_MAX) == 0);
    all.add(Expansion::wotlk, Op::cost, true, {1, 0, 0x80000000}, 600);
    BOOST_TEST(all.apply(mine, Op::cost, INT32_MAX) == INT32_MAX);
}

BOOST_AUTO_TEST_CASE(what_the_client_has_no_place_for)
{
    Modifiers all{3};
    BOOST_TEST(all.add(Expansion::tbc, Op::cost, true, {0, 0, 1}, 5).empty());
    BOOST_TEST(all.add(Expansion::wotlk, Op::cost, true, {0, 0, 1}, 5).size() == 1U);
    BOOST_TEST(all.add(Expansion::classic, static_cast<Op>(29), false, {1, 0, 0}, 5).empty());
    BOOST_TEST(all.add(Expansion::tbc, static_cast<Op>(29), false, {1, 0, 0}, 5).size() == 1U);
    BOOST_TEST(all.add(Expansion::wotlk, static_cast<Op>(31), false, {1, 0, 0}, 5).empty());
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(cast_results)

// Each version's numbers follow each other: none lacks, none twice.
BOOST_AUTO_TEST_CASE(every_number_once)
{
    for (auto const& [version, count, first] :
         {std::tuple{Expansion::classic, 146, 0}, {Expansion::tbc, 169, 0}, {Expansion::wotlk, 186, 1}})
    {
        std::vector<int> seen(256);
        int given = 0;
        for (auto const& row : detail::cast_results)
            if (auto const number = number_of(row.result, version))
            {
                ++seen[*number];
                ++given;
            }
        BOOST_TEST(given == count);
        for (int i = first; i < first + count; ++i)
            BOOST_TEST(seen[static_cast<std::size_t>(i)] == 1, to_string(version) << " " << i);
        for (auto const& row : detail::cast_results)
            if (row.result != CastResult::none)
                BOOST_TEST(seen[told_as(row.result, version)] == 1);
    }
    BOOST_TEST(int{told_as(CastResult::dont_report, Expansion::classic)} == 0x17);
    BOOST_TEST(int{told_as(CastResult::dont_report, Expansion::tbc)} == 0x19);
    BOOST_TEST(int{told_as(CastResult::dont_report, Expansion::wotlk)} == 0x1B);
    BOOST_TEST(told_as(CastResult::already_at_full_mana, Expansion::classic) ==
               *number_of(CastResult::already_at_full_power, Expansion::classic));
    BOOST_TEST(told_as(CastResult::summon_pending, Expansion::tbc) == *number_of(CastResult::error, Expansion::tbc));
}

BOOST_AUTO_TEST_SUITE_END()
