// SPDX-License-Identifier: MIT
// One stack that is never shared out: what comes out of a letter.
#include "game/items/Holdings.h"

#include <boost/test/unit_test.hpp>

using namespace cm;
using namespace cm::items;

BOOST_AUTO_TEST_CASE(a_whole_stack_goes_on_one_or_apart)
{
    ItemKind const cloth{.entry = 1, .stack = 20};
    ItemKind const sword{.entry = 2};
    Holdings all{link::Expansion::tbc};
    all.add({.id = 1, .kind = &cloth, .count = 15, .place = {Place::own, 23}});
    all.add({.id = 2, .kind = &cloth, .count = 12, .place = {Place::own, 25}});
    all.add({.id = 3, .kind = &sword, .place = {Place::own, 24}});
    Held like{.kind = &cloth, .place = {}};
    auto on_second = all;
    BOOST_REQUIRE(on_second.gain_whole(like, 8, 0).has_value()); // 15 and 8 are too many, 12 and 8 are not
    BOOST_TEST(on_second.at({Place::own, 23})->count == 15U);
    BOOST_TEST(on_second.at({Place::own, 25})->count == 20U);
    BOOST_TEST(on_second.sound());
    auto apart = all;
    BOOST_REQUIRE(apart.gain_whole(like, 9, 0).has_value());
    BOOST_TEST(apart.at({Place::own, 23})->count == 15U);
    BOOST_TEST(apart.at({Place::own, 26})->count == 9U);
    BOOST_TEST(!apart.at({Place::own, 26})->single);
    like.single = true; // unlike another
    auto alone = all;
    BOOST_REQUIRE(alone.gain_whole(like, 1, 0).has_value());
    BOOST_TEST(alone.at({Place::own, 26})->count == 1U);
    BOOST_TEST(!all.gain_whole(like, 21, 0).has_value());
}

// No free place: a stack with room for a part of it does not help.
BOOST_AUTO_TEST_CASE(a_whole_stack_without_a_place)
{
    ItemKind const cloth{.entry = 1, .stack = 20};
    Holdings all{link::Expansion::tbc};
    for (std::uint8_t slot = slot::backpack_start; slot < slot::backpack_end; ++slot)
        all.add({.id = slot, .kind = &cloth, .count = 15, .place = {Place::own, slot}});
    Held const like{.kind = &cloth, .place = {}};
    auto some = all;
    BOOST_TEST(some.gain_whole(like, 5, 0).has_value());
    auto const refused = all.gain_whole(like, 6, 0);
    BOOST_REQUIRE(!refused.has_value());
    BOOST_TEST((refused.error().error == InventoryError::full));
}
