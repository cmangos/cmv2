// SPDX-License-Identifier: MIT
#include "game/spells/Cooldowns.h"
#include "game/spells/tests/SomeSpells.h"

#include <boost/test/unit_test.hpp>

using namespace cm::spells;
using cm::spells::test::made;

BOOST_AUTO_TEST_SUITE(cooldowns)

BOOST_AUTO_TEST_CASE(the_latest_end_counts)
{
    auto const blink = made([](auto& s) { s.id = 1; s.category = 47; s.start_recovery_category = 133; s.start_recovery_time = 1500; });
    auto const nova = made([](auto& s) { s.id = 2; s.category = 47; s.start_recovery_category = 133; s.start_recovery_time = 1500; });
    auto const other = made([](auto& s) { s.id = 3; });
    Cooldowns all;
    BOOST_TEST(all.left(blink, 0, 0, 100) == 0);
    all.start(1, 0, {.spell_ms = 15000, .category = 47, .category_ms = 4000, .global_category = 133, .global_ms = 1500}, 1000);
    BOOST_TEST(all.left(blink, 0, 0, 1000) == 15000);
    BOOST_TEST(all.left(nova, 0, 0, 1000) == 4000);
    BOOST_TEST(all.left(other, 0, 0, 1000) == 0);
    BOOST_TEST(all.global_left(nova, 1000) == 1500);
    BOOST_TEST(all.global_left(other, 1000) == 0);
    BOOST_TEST(all.left(blink, 0, 0, 15999) == 1);
    BOOST_TEST(all.left(blink, 0, 0, 16000) == 0);
    all.clear_global(133); // it did not happen after all
    BOOST_TEST(all.global_left(nova, 1000) == 0);
    all.clear(1);
    BOOST_TEST(all.left(nova, 0, 0, 1000) == 0); // the category too
    BOOST_TEST(all.all().empty());
}

BOOST_AUTO_TEST_CASE(an_item_waits_for_itself)
{
    auto const spell = made([](auto& s) { s.id = 439; });
    auto const potion = made([](auto& s) { s.id = 440; });
    Cooldowns all;
    all.start(439, 118, {.category = 4, .category_ms = 120000}, 0);
    BOOST_TEST(all.left(spell, 118, 4, 0) == 120000);
    BOOST_TEST(all.left(potion, 858, 4, 0) == 120000); // another potion
    BOOST_TEST(all.left(spell, 0, 0, 0) == 0);         // the spell, without a potion
    all.start(439, 5, {.spell_ms = 10}, 0);
    BOOST_TEST(all.all().size() == 2U);
}

BOOST_AUTO_TEST_CASE(held_until_its_event)
{
    auto const stealth = made([](auto& s) { s.id = 1784; });
    Recovery const ten_seconds{.spell_ms = 10000, .on_event = true};
    Cooldowns all;
    BOOST_TEST(!all.event(1784, ten_seconds, 0));
    all.start(1784, 0, ten_seconds, 0);
    BOOST_TEST(all.left(stealth, 0, 0, 1000000) == Cooldowns::never);
    all.forget_ended(1000000);
    BOOST_TEST(all.event(1784, ten_seconds, 1000000));
    BOOST_TEST(all.left(stealth, 0, 0, 1000000) == 10000);
    BOOST_TEST(!all.event(1784, ten_seconds, 1000000)); // once
    all.forget_ended(1010000);
    BOOST_TEST(all.all().empty());
}

BOOST_AUTO_TEST_CASE(a_school_that_is_closed)
{
    auto const fire = made([](auto& s) { s.id = 133; s.school_mask = 4; s.prevention_type = prevention::silence; });
    auto const frost = made([](auto& s) { s.id = 116; s.school_mask = 16; s.prevention_type = prevention::silence; });
    auto const both = made([](auto& s) { s.id = 44614; s.school_mask = 20; s.prevention_type = prevention::silence; });
    auto const flask = made([](auto& s) { s.id = 5; s.school_mask = 4; });
    Cooldowns all;
    all.lock_schools(4, 8000);
    BOOST_TEST(all.left(fire, 0, 0, 0) == 8000);
    BOOST_TEST(all.left(frost, 0, 0, 0) == 0);
    BOOST_TEST(all.left(both, 0, 0, 0) == 8000);
    BOOST_TEST(all.left(flask, 0, 0, 0) == 0); // what a silence does not stop
    all.forget_ended(8000);
    BOOST_TEST(all.left(fire, 0, 0, 0) == 0);
}

BOOST_AUTO_TEST_CASE(one_that_holds_every_spell)
{
    auto const any = made([](auto& s) { s.id = 9; });
    Cooldowns all;
    all.start(5019, 0, {.category = 351, .category_ms = 1500, .every_spell = true}, 0);
    BOOST_TEST(all.left(any, 0, 0, 0) == 1500);
    all.clear_all();
    BOOST_TEST(all.left(any, 0, 0, 0) == 0);
    // Kept from before: as it was.
    all.restore({.spell = 9, .spell_end = 700});
    all.restore({.spell = 9, .spell_end = 600});
    BOOST_TEST(all.left(any, 0, 0, 0) == 600);
}

BOOST_AUTO_TEST_SUITE_END()
