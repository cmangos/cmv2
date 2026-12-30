// SPDX-License-Identifier: MIT
// What the rules say of what a character has, on items made up here, without a world. As a client asks it, in the three versions:
// map/tests/ItemsTests.cpp.
#include "game/items/Holdings.h"
#include "game/items/Ids.h"

#include <boost/test/unit_test.hpp>

#include <array>
#include <map>

using namespace cm;
using namespace cm::items;
using link::Expansion;
using Error = InventoryError;

namespace
{

constexpr std::uint8_t own = Place::own;

struct Warrior final : Wearer
{
    Warrior()
    {
        class_id = 1;
        race = 1;
        team = 2;
        level = 10;
    }
    [[nodiscard]] std::uint32_t skill(std::uint32_t line) const override { return skills.contains(line) ? skills.at(line) : 0; }
    [[nodiscard]] bool knows(std::uint32_t) const override { return false; }
    [[nodiscard]] std::uint32_t faction_rank(std::uint32_t) const override { return 3; }
    std::map<std::uint32_t, std::uint32_t> skills{{43, 1}, {55, 1}, {433, 1}};
};

ItemKind kind(std::uint32_t entry, Type type, std::uint8_t item_class = item_class::armor, std::uint8_t subclass = 0)
{
    ItemKind out;
    out.entry = entry;
    out.item_class = item_class;
    out.item_subclass = subclass;
    out.inventory_type = static_cast<std::uint8_t>(type);
    return out;
}
ItemKind stack_of(std::uint32_t entry, std::uint32_t stack, std::uint32_t family = 0)
{
    auto out = kind(entry, Type::none, 7);
    out.stack = stack;
    out.bag_family = family;
    return out;
}
ItemKind bag(std::uint32_t entry, std::uint8_t size, std::uint8_t item_class = item_class::container, std::uint8_t subclass = 0)
{
    auto out = kind(entry, Type::bag, item_class, subclass);
    out.container_slots = size;
    return out;
}

ItemKind const shirt = kind(1, Type::body);
ItemKind const herb = stack_of(2, 20, 0x20);
ItemKind const arrow = [] {
    auto out = stack_of(3, 200, 0x1);
    out.item_class = item_class::projectile;
    out.inventory_type = static_cast<std::uint8_t>(Type::ammo);
    return out;
}();
ItemKind const bag4 = bag(4, 4);
ItemKind const herbs = bag(5, 2, item_class::container, 2);
ItemKind const quiver = bag(6, 3, item_class::quiver, 2);
ItemKind const sword = kind(7, Type::weapon, item_class::weapon, 7);
ItemKind const claymore = kind(8, Type::two_hand, item_class::weapon, 8);
ItemKind const shield = kind(9, Type::shield, item_class::armor, 6);

Held held(std::uint64_t id, ItemKind const& of, Place at, std::uint32_t count = 1)
{
    Held out;
    out.id = id;
    out.kind = &of;
    out.count = count;
    out.place = at;
    return out;
}
Held like(ItemKind const& of)
{
    return held(0, of, {});
}

std::uint32_t entry(Holdings const& all, std::uint8_t in, std::uint8_t slot)
{
    auto const* const there = all.at({in, slot});
    return there != nullptr ? there->kind->entry : 0;
}
std::uint32_t count(Holdings const& all, std::uint8_t in, std::uint8_t slot)
{
    auto const* const there = all.at({in, slot});
    return there != nullptr ? there->count : 0;
}
int code(Checked const& answer)
{
    return answer ? 0 : static_cast<int>(answer.error().error);
}
int code(Error error)
{
    return static_cast<int>(error);
}

} // namespace

BOOST_AUTO_TEST_SUITE(what_is_carried)

BOOST_AUTO_TEST_CASE(the_places_of_each_version)
{
    struct Range
    {
        Expansion version;
        int first;
        int last;
    };
    for (auto const version : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
    {
        std::vector<Range> ranges{{version, 0, 38}};
        if (version == Expansion::classic)
            ranges.insert(ranges.end(), {{version, 39, 68}, {version, 81, 96}});
        else
            ranges.insert(ranges.end(), {{version, 39, 73}, {version, 86, version == Expansion::wotlk ? 149 : 117}});
        Holdings const all{version};
        for (int slot = 0; slot < 255; ++slot)
        {
            bool const there = std::ranges::any_of(ranges, [&](Range const& one) { return slot >= one.first && slot <= one.last; });
            BOOST_TEST(all.valid({own, static_cast<std::uint8_t>(slot)}) == there, link::to_string(version) << " " << slot);
            bool const bags = (slot >= 19 && slot < 23) || (version == Expansion::classic ? slot >= 63 && slot < 69 : slot >= 67 && slot < 74);
            BOOST_TEST(all.takes_bag(static_cast<std::uint8_t>(slot)) == bags);
        }
    }
}

BOOST_AUTO_TEST_CASE(what_is_given_finds_its_place)
{
    Holdings all{Expansion::tbc};
    all.add(held(1, bag4, {own, 19}));
    all.add(held(2, herbs, {own, 20}));
    all.add(held(3, herb, {own, 30}, 15));
    // On what it has, then in the bag made for it, then the backpack.
    BOOST_TEST(code(all.gain(like(herb), 5 + 40 + 1, 7)) == 0);
    BOOST_TEST(count(all, own, 30) == 20U);
    BOOST_TEST(count(all, 20, 0) == 20U);
    BOOST_TEST(count(all, 20, 1) == 20U);
    BOOST_TEST(count(all, own, 23) == 1U);
    BOOST_TEST(all.at({20, 0})->gained == 7U);
    BOOST_TEST(all.sound());
    // One unlike the others stays alone.
    auto text = like(herb);
    text.single = true;
    BOOST_TEST(code(all.gain(text, 1, 8)) == 0);
    BOOST_TEST(count(all, own, 24) == 1U);
}

BOOST_AUTO_TEST_CASE(what_is_given_at_a_place)
{
    Warrior const who;
    Holdings all{Expansion::wotlk};
    all.add(held(1, bag4, {own, 19}));
    all.add(held(2, herb, {19, 1}, 18));
    BOOST_TEST(code(all.gain_at(like(herb), 5, 0, {19, 1}, who)) == 0);
    BOOST_TEST(count(all, 19, 1) == 20U);
    BOOST_TEST(count(all, 19, 0) == 3U); // the rest, in the same bag
    BOOST_TEST(code(all.gain_at(like(shirt), 1, 0, {own, 3}, who)) == 0); // put on at once
    BOOST_TEST(entry(all, own, 3) == 1U);
    BOOST_TEST(all.sound());
    for (auto const& [what, many, where, why] : {std::tuple{&shirt, 1U, Place{own, 3}, Error::cannot_stack}, std::tuple{&sword, 2U, Place{own, 15}, Error::not_equippable},
             std::tuple{&shirt, 1U, Place{own, 5}, Error::wrong_slot}, std::tuple{&shirt, 1U, Place{own, 40}, Error::wrong_slot}, // the bank
             std::tuple{&shirt, 1U, Place{20, 0}, Error::wrong_slot}})
    {
        auto copy = all;
        BOOST_TEST(code(copy.gain_at(like(*what), many, 0, where, who)) == code(why));
    }
}

BOOST_AUTO_TEST_CASE(what_it_begins_with_is_put_on)
{
    Warrior const who;
    Holdings all{Expansion::classic};
    BOOST_TEST(all.begin_with(like(quiver), 1, 0, who) == 0U);
    BOOST_TEST(all.begin_with(like(arrow), 250, 1, who) == 0U);
    BOOST_TEST(entry(all, own, 19) == 6U);
    BOOST_TEST(count(all, 19, 0) == 200U);
    BOOST_TEST(count(all, 19, 1) == 50U);
    BOOST_TEST(all.begin_with(like(sword), 2, 2, who) == 0U); // the second in its pack: it does not hold two
    BOOST_TEST(entry(all, own, 15) == 7U);
    BOOST_TEST(entry(all, own, 16) == 0U);
    BOOST_TEST(entry(all, own, 23) == 7U);
    BOOST_TEST(all.begin_with(like(shield), 1, 3, who) == 0U);
    BOOST_TEST(entry(all, own, 16) == 9U);
    BOOST_TEST(all.begin_with(like(claymore), 1, 4, who) == 0U); // no hand is free
    BOOST_TEST(entry(all, own, 24) == 8U);
    BOOST_TEST(all.begin_with(like(shirt), 20, 5, who) == 5U); // one on it, fourteen in its pack
    BOOST_TEST(entry(all, own, 3) == 1U);
    BOOST_TEST(all.sound());
}

BOOST_AUTO_TEST_CASE(the_bank)
{
    Warrior who;
    Holdings all{Expansion::classic};
    all.add(held(1, herb, {own, 23}, 15));
    all.add(held(2, herb, {own, 40}, 10));
    all.add(held(3, herbs, {own, 63}));
    auto closed = all;
    BOOST_TEST(code(closed.deposit({own, 23}, who)) == code(Error::far_from_bank));
    who.at_bank = true;
    who.bank_bag_slots = 1;
    BOOST_TEST(code(all.deposit({own, 23}, who)) == 0);
    BOOST_TEST(count(all, own, 40) == 20U);
    BOOST_TEST(count(all, 63, 0) == 5U); // the bag made for it before a plain place
    BOOST_TEST(code(all.withdraw({own, 40}, who)) == 0);
    BOOST_TEST(count(all, own, 23) == 20U);
    BOOST_TEST(all.sound());
    auto wrong = all;
    BOOST_TEST(code(wrong.withdraw({own, 23}, who)) == code(Error::wrong_slot)); // not in the bank
}

BOOST_AUTO_TEST_CASE(what_is_taken)
{
    Holdings all{Expansion::tbc};
    all.add(held(1, bag4, {own, 19}));
    all.add(held(2, herb, {19, 0}, 15));
    auto const lose = [&](std::uint64_t id, std::uint32_t many) {
        auto copy = all;
        return code(copy.lose(id, many));
    };
    BOOST_TEST(lose(2, 16) == code(Error::split_too_many));
    BOOST_TEST(lose(9, 1) == code(Error::not_found));
    BOOST_TEST(lose(0, 1) == code(Error::not_found));
    BOOST_TEST(lose(1, 0) == code(Error::not_empty));
    BOOST_TEST(code(all.lose(2, 5)) == 0);
    BOOST_TEST(count(all, 19, 0) == 10U);
    BOOST_TEST(code(all.lose(2, 0)) == 0);
    BOOST_TEST(code(all.lose(1, 0)) == 0);
    BOOST_TEST(entry(all, own, 19) == 0U);
    BOOST_TEST(all.sound());
}

// Of two rows at one place, or of one out of every place, nothing is lost: they are kept out, and what holds them stays.
BOOST_AUTO_TEST_CASE(rows_that_make_no_sense)
{
    Warrior const who;
    Holdings all{Expansion::tbc};
    all.add(held(1, shirt, {own, 23}));
    all.add(held(2, shirt, {own, 23}));
    all.add(held(3, shirt, {own, 80})); // no place of any version
    BOOST_TEST(all.items().size() == 3U);
    BOOST_TEST(all.at({own, 23})->id == 1U);
    BOOST_TEST(!all.items()[1].placed);
    BOOST_TEST(!all.items()[2].placed);
    BOOST_TEST(all.sound());
    auto fixed = held(4, bag4, {own, 19});
    fixed.fixed = true;
    all.add(fixed);
    auto copy = all;
    BOOST_TEST(code(copy.destroy({own, 19}, 0, who)) == code(Error::not_now));
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(kinds)

BOOST_AUTO_TEST_CASE(what_is_read_of_a_card)
{
    client::ItemNumbers n;
    n.item_class = item_class::weapon;
    n.item_subclass = 7;
    n.stackable = -1;
    n.max_count = -1;
    n.container_slots = 60;
    auto const odd = item_kind(5, n);
    BOOST_TEST(int{odd.container_slots} == 36); // what its client's fields hold
    BOOST_TEST(odd.stack == 1U);                 // a bag never stacks
    BOOST_TEST(odd.most == 0U);
    n.container_slots = 0;
    BOOST_TEST(item_kind(5, n).stack == 0x7FFFFFFFU);
    n.stackable = 0;
    BOOST_TEST(item_kind(5, n).stack == 1U);

    n.armor = 12;
    n.delay_ms = 2600;
    n.damages[0] = {.min = 3, .max = 7, .school = 0};
    n.stats[0] = {.type = 7, .value = -2};
    n.stats[1] = {.type = -1, .value = 9}; // none
    n.spells[0] = {.spell = 100, .trigger = 0}; // when it is used
    n.spells[1] = {.spell = 101, .trigger = 1}; // while it is worn
    n.spells[2] = {.spell = 102, .trigger = 2}; // on a hit
    n.resistances = {1, 2, 3, 4, 5, 6};
    n.item_set = 9;
    auto const worth = stats_item(n);
    BOOST_TEST(worth.armor == 12U);
    BOOST_TEST(worth.delay_ms == 2600U);
    BOOST_TEST(worth.damages[0].max == 7);
    BOOST_TEST(int{worth.bonuses[0].type} == 7);
    BOOST_TEST(worth.bonuses[0].amount == -2);
    BOOST_TEST(worth.bonuses[1].amount == 0);
    BOOST_TEST((worth.spells == std::array<std::uint32_t, 5>{0, 101, 0, 0, 0}));
    BOOST_TEST(worth.resistances[5] == 6);
    BOOST_TEST(worth.item_set == 9U);
}

BOOST_AUTO_TEST_CASE(where_each_kind_is_worn)
{
    auto const slots = [](ItemKind const& of, std::uint8_t class_id = 1, bool dual = false, bool grip = false) {
        auto const all = worn_slots(of, class_id, dual, grip);
        std::vector<int> out;
        for (std::size_t i = 0; i < all.count; ++i)
            out.push_back(all.slots.at(i));
        return out;
    };
    BOOST_TEST((slots(sword) == std::vector{15}));
    BOOST_TEST((slots(sword, 1, true) == std::vector{15, 16}));
    BOOST_TEST((slots(claymore, 1, true) == std::vector{15}));
    BOOST_TEST((slots(claymore, 1, true, true) == std::vector{15, 16}));
    BOOST_TEST((slots(bag4) == std::vector{19, 20, 21, 22}));
    BOOST_TEST(slots(arrow).empty());
    BOOST_TEST((slots(kind(1, Type::robe)) == std::vector{4}));
    BOOST_TEST((slots(kind(1, Type::finger)) == std::vector{10, 11}));
    auto const libram = kind(1, Type::relic, item_class::armor, 7);
    BOOST_TEST(slots(libram).empty());
    BOOST_TEST((slots(libram, 2) == std::vector{17}));
}

BOOST_AUTO_TEST_CASE(what_goes_in_a_bag)
{
    BOOST_TEST(goes_in_bag(herb, herbs));
    BOOST_TEST(!goes_in_bag(shirt, herbs));
    BOOST_TEST(goes_in_bag(shirt, bag4));
    BOOST_TEST(goes_in_bag(arrow, quiver));
    BOOST_TEST(!goes_in_bag(herb, quiver));
    BOOST_TEST(!goes_in_bag(herb, sword)); // it is no bag
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_CASE(numbers_are_drawn_once_each)
{
    Ids ids;
    BOOST_TEST(ids.take() == 0U);
    ids.add(10, 11);
    ids.add(20, 24);
    ids.add(0, 5); // no number is 0
    ids.add(7, 6);
    BOOST_TEST(ids.left() == 7U);
    BOOST_TEST(ids.take() == 10U);
    BOOST_TEST((ids.take_run(3) == std::optional<std::uint64_t>{20})); // 11 is passed over
    BOOST_TEST(ids.left() == 2U);
    BOOST_TEST(!ids.take_run(3).has_value());
}
