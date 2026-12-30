// SPDX-License-Identifier: MIT
// What a player does with its items, in the three versions, as its client asks: each request and each refusal (its code, its items, their
// order); what its client and the others are told; what is kept. Items and money given and taken together. A client that lies, or floods. And
// thousands of requests at random: nothing lost, made or in two places; the rows, the fields, what the client holds and what is kept say the
// same, and a map that falls in the middle brings back what it wrote. What it begins with, the bank, the commands, the cards.
#define BOOST_TEST_MODULE map_items
#include <boost/test/included/unit_test.hpp>

#include "map/tests/ItemsPlay.h"

#include "game/client/Languages.h"
#include "game/client/packets/Chat.h"
#include "game/client/packets/Items.h"
#include "game/client/packets/Vendor.h"

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;
using world::Deal;


BOOST_AUTO_TEST_SUITE(items_moved)

BOOST_AUTO_TEST_CASE(a_move_a_swap_and_a_merge_are_one_update)
{
    in_every_version([](Expansion expansion) {
        auto who = character();
        put(who.rows, 19, bag6);                              // 1000
        put(who.rows, 23, herb, 15);                          // 1001
        put(who.rows, 24, shirt);                             // 1002
        put(who.rows, 0, herb, 12, 1000);                     // 1003, in the bag
        Play t{expansion, std::move(who)};
        t.check();
        // To an empty place of the bag: the bag, the item, the player, in one update.
        auto const moved = t.client.at(1, own, 24);
        BOOST_TEST(t.swap(19, 5, own, 24) == 0);
        BOOST_TEST(t.entry(19, 5) == shirt);
        BOOST_TEST(t.client.blocks.size() == 3U);
        BOOST_TEST(t.client.blocks.back() == "values 1");
        BOOST_TEST(t.client.at(1, 19, 5) == moved);
        t.check();
        // Two against each other.
        BOOST_TEST(t.swap(19, 5, own, 23) == 0);
        BOOST_TEST(t.entry(19, 5) == herb);
        BOOST_TEST(t.entry(own, 23) == shirt);
        t.check();
        // On its kind: what fits; the rest stays.
        BOOST_TEST(t.swap(19, 5, 19, 0) == 0);
        BOOST_TEST(t.count(19, 5) == 20);
        BOOST_TEST(t.count(19, 0) == 7);
        BOOST_TEST(t.client.blocks.size() == 2U); // the two counts alone
        BOOST_TEST(t.client.destroyed.empty());
        t.check();
        // The last of it: destroyed, then the place emptied.
        BOOST_TEST(t.split(19, 5, own, 30, 15) == 0);
        BOOST_TEST(t.swap(19, 5, 19, 0) == 0);
        BOOST_TEST(t.count(19, 5) == 12);
        BOOST_TEST(t.client.destroyed.size() == 1U);
        BOOST_TEST(t.rows().item.size() == 4U);
        t.check();
        // In its own slots: the version's order of the two.
        BOOST_TEST(t.swap_own(30, 38) == 0);
        BOOST_TEST(t.entry(own, 38) == herb);
        // In a bag, then the backpack: the first free place.
        BOOST_TEST(t.store(own, 38, 19) == 0);
        BOOST_TEST(t.entry(own, 38) == 0);
        BOOST_TEST(t.count(19, 5) == 20); // on its kind first
        BOOST_TEST(t.count(19, 0) == 7);
        BOOST_TEST(t.store(19, 0, own) == 0);
        BOOST_TEST(t.count(own, 24) == 7);
        t.check();
    });
}

BOOST_AUTO_TEST_CASE(a_stack_is_split_with_an_id_of_the_reserve)
{
    in_every_version([](Expansion expansion) {
        auto who = character();
        put(who.rows, 19, bag4);
        put(who.rows, 23, herb, 20);
        who.rows.item.back().creator_id = 77;
        Play t{expansion, std::move(who)};
        BOOST_TEST(t.split(own, 23, 19, 2, 3) == 0);
        BOOST_TEST(t.count(own, 23) == 17);
        BOOST_TEST_REQUIRE(t.count(19, 2) == 3);
        BOOST_TEST(t.at(19, 2)->item_id == 5000);
        BOOST_TEST((t.at(19, 2)->creator_id == std::optional<std::int32_t>{77}));
        // The place, the rest of the stack, then the new one created.
        BOOST_TEST_REQUIRE(t.client.blocks.size() == 3U);
        BOOST_TEST(t.client.blocks.back().starts_with("create "));
        t.check();
        // On another of its kind: no id drawn.
        BOOST_TEST(t.split(own, 23, 19, 2, 17 - 1) == 0);
        BOOST_TEST(t.count(19, 2) == 19);
        BOOST_TEST(t.ids_left() == 1'000'000U - 5000U);
        // What does not fit stays.
        BOOST_TEST(t.split(19, 2, own, 23, 18) == 0);
        BOOST_TEST(t.split(own, 23, 19, 0, 10) == 0);
        BOOST_TEST(t.count(19, 0) + t.count(19, 2) + t.count(own, 23) == 20);
        // Anywhere in a bag: a free place, not where it was.
        auto const before = t.rows().item.size();
        BOOST_TEST(t.split(19, 0, 19, 255, 4) == 0);
        BOOST_TEST(t.rows().item.size() >= before);
        t.check();

        BOOST_TEST(t.split(19, 0, own, 30, 0) == code(Refused::cannot_split));
        BOOST_TEST(t.split(19, 0, own, 30, static_cast<std::uint32_t>(t.count(19, 0))) == code(Refused::cannot_split));
        BOOST_TEST(t.split(19, 0, own, 30, 200) == code(Refused::split_too_many));
        if (expansion == Expansion::wotlk)
            BOOST_TEST(t.split(19, 0, own, 30, 0xFFFFFFFF) == code(Refused::split_too_many));
        BOOST_TEST(t.split(own, 38, own, 30, 1) == code(Refused::not_found));
        // The reserve is empty: not now, and nothing changed.
        auto const was = t.rows();
        BOOST_TEST(t.shared().goods.ids.take_run(t.ids_left()).has_value());
        BOOST_TEST(t.split(19, 0, own, 30, 1) == code(Refused::not_now));
        BOOST_TEST((t.rows() == was));
        t.check();
    });
}

BOOST_AUTO_TEST_CASE(what_is_put_on_is_seen_counts_and_binds)
{
    in_every_version([](Expansion expansion) {
        auto who = character();
        put(who.rows, 23, chest);
        put(who.rows, 24, shield);
        put(who.rows, 25, ring_boe);
        put(who.rows, 26, bag6);
        who.rows.item_enchantment.push_back({1000, 0, 60300, 0, 0}); // 7 stamina
        Play t{expansion, std::move(who)};
        t.enter(character(2));
        t.tick();
        t.tick();
        auto const worn = [&](std::uint8_t slot) {
            auto const all = world::worn(t.m(), t.e()).items;
            auto const item = std::ranges::find(all, slot, &stats::WornItem::slot);
            return item == all.end() ? stats::WornItem{} : *item;
        };
        static int dressed = 0;
        dressed = 0;
        t.shared().subjects.dresses([](world::MapCopy&, entt::entity) { ++dressed; });
        BOOST_TEST(world::worn(t.m(), t.e()).items.empty());

        // The skill of plate is not hers: refused; given, taken.
        BOOST_TEST(t.equip(own, 23) == code(Refused::proficiency));
        t.rows().character_skill.push_back({.skill_id = 293, .skill_value = 1, .skill_max = 1});
        BOOST_TEST(t.equip(own, 23) == 0);
        BOOST_TEST(t.entry(own, 4) == chest);
        // Its characteristics are told of it: what it is worth, what is on it.
        BOOST_TEST(dressed == 1);
        BOOST_REQUIRE(worn(4).item != nullptr);
        BOOST_TEST(worn(4).item->armor == 200U);
        BOOST_TEST(int{worn(4).item->bonuses[1].type} == 4);
        BOOST_TEST(worn(4).item->bonuses[1].amount == 5);
        BOOST_TEST(worn(4).enchantments[0] == 60300U);
        BOOST_TEST(!worn(4).broken);
        // All in one update for its client; the others see it in theirs.
        auto const visible = expansion == Expansion::wotlk ? Field::PLAYER_VISIBLE_ITEM_5_ENTRYID
                                                           : Field::PLAYER_VISIBLE_ITEM_5_0;
        BOOST_TEST(t.client.word(1, visible) == static_cast<std::uint32_t>(chest));
        auto const seen = std::ranges::find_if(t.sent, [](Sent const& s) {
            return s.opcode == Opcode::SMSG_UPDATE_OBJECT && s.to == std::vector<std::uint64_t>{102};
        });
        BOOST_TEST_REQUIRE((seen != t.sent.end()));
        auto const told = client::read_values_update(seen->body);
        BOOST_TEST_REQUIRE(told.has_value(), (told ? std::string{} : told.error()));
        BOOST_TEST(told->guid == 1U);
        BOOST_TEST(told->values.at(client::slot(visible).value().position) == static_cast<std::uint32_t>(chest));
        BOOST_TEST(told->values.at(client::slot(visible).value().position + 1U) == 60300U); // its enchantment
        auto const private_slot = client::slot(Field::PLAYER_FIELD_INV_SLOT_HEAD).value().position + 8U;
        BOOST_TEST((private_slot >= told->set.size() || !told->set[private_slot]));
        t.check();

        // Bound when put on, in the same update; the bag has no bond.
        BOOST_TEST(t.equip(own, 24) == 0);
        BOOST_TEST(t.at(own, 16)->flags == 1);
        BOOST_TEST(t.equip(own, 25) == 0);
        BOOST_TEST(t.at(own, 10)->flags == 1);
        BOOST_TEST(t.equip(own, 26) == 0);
        BOOST_TEST(t.entry(own, 19) == bag6);
        BOOST_TEST(t.at(own, 19)->flags == 0);
        t.check();

        // Off.
        dressed = 0;
        BOOST_TEST(t.swap(19, 3, own, 4) == 0);
        BOOST_TEST(dressed == 1);
        BOOST_TEST((worn(4).item == nullptr));
        BOOST_TEST(t.swap(own, 30, 19, 3) == 0); // what is not worn is nothing to them
        BOOST_TEST(t.swap(19, 3, own, 30) == 0);
        BOOST_TEST(dressed == 1);
        BOOST_TEST(t.client.word(1, visible) == 0U);
        // Again, dropped on its slot, by its place then by its GUID.
        BOOST_TEST(t.swap(own, 4, 19, 3) == 0);
        BOOST_TEST((worn(4).item != nullptr));
        BOOST_TEST(t.swap(19, 3, own, 4) == 0);
        auto const guid = t.client.at(1, 19, 3);
        Bytes body(9);
        for (unsigned i = 0; i < 8; ++i)
            body[i] = static_cast<std::uint8_t>(guid >> (8 * i));
        body[8] = 4;
        BOOST_TEST(t.ask(Opcode::CMSG_AUTOEQUIP_ITEM_SLOT, body) == 0);
        BOOST_TEST(t.entry(own, 4) == chest);
        t.check();
    });
}

BOOST_AUTO_TEST_CASE(the_hands)
{
    in_every_version([](Expansion expansion) {
        auto who = character();
        put(who.rows, 15, blade);   // 1000
        put(who.rows, 16, shield);  // 1001
        put(who.rows, 19, bag4);    // 1002
        put(who.rows, 1, claymore, 1, 1002);
        put(who.rows, 23, orb);
        put(who.rows, 24, blade);
        Play t{expansion, std::move(who)};
        auto const main = t.client.at(1, own, 15);
        auto const two = t.client.at(1, 19, 1);
        // Dropped on the main hand, the off hand taken: refused, both named, the hand first; to the off
        // hand: not its place.
        BOOST_TEST(t.swap(own, 15, 19, 1) == code(Refused::no_free_slot));
        BOOST_TEST(t.client.failures[0].item == main);
        BOOST_TEST(t.client.failures[0].other == two);
        BOOST_TEST(int{t.client.failures[0].bag} == 255);
        BOOST_TEST(t.swap(own, 16, 19, 1) == code(Refused::wrong_slot));
        // By itself: both hands go to the bag it was in.
        BOOST_TEST(t.equip(19, 1) == 0);
        BOOST_TEST(t.entry(own, 15) == claymore);
        BOOST_TEST(t.entry(own, 16) == 0);
        BOOST_TEST(t.entry(19, 1) == blade);
        BOOST_TEST(t.entry(19, 0) == shield);
        BOOST_TEST(t.client.word(1, expansion == Expansion::wotlk ? Field::PLAYER_VISIBLE_ITEM_17_ENTRYID
                                                                 : Field::PLAYER_VISIBLE_ITEM_17_0) == 0U);
        t.check();
        // Beside it, nothing.
        BOOST_TEST(t.equip(own, 23) == code(Refused::two_handed));
        BOOST_TEST(t.swap(own, 16, own, 23) == code(Refused::two_handed));
        BOOST_TEST(t.equip(19, 0) == code(Refused::two_handed));
        // One hand again; the second weapon needs the skill of both.
        BOOST_TEST(t.equip(own, 24) == 0);
        BOOST_TEST(t.entry(own, 24) == claymore);
        BOOST_TEST(t.swap(own, 16, 19, 1) == code(Refused::dual_wield));
        BOOST_TEST(t.equip(19, 1) == 0); // so by itself in the main hand
        BOOST_TEST(t.entry(own, 16) == 0);
        t.knows(674);
        BOOST_TEST(t.equip(19, 1) == 0);
        BOOST_TEST(t.entry(own, 15) == blade);
        BOOST_TEST(t.entry(own, 16) == blade);
        BOOST_TEST(t.swap_own(15, 16) == 0);
        t.check();
        if (expansion == Expansion::wotlk)
        {
            t.knows(46917);
            BOOST_TEST(t.swap(own, 16, own, 24) == 0);
            BOOST_TEST(t.entry(own, 16) == claymore);
            t.check();
            // By itself: beside the first, in the free hand.
            BOOST_TEST(t.swap(own, 24, own, 16) == 0);
            BOOST_TEST(t.store(own, 16, own) == 0);
            BOOST_TEST(t.settle({.gains = {t.gain(claymore, 1)}}).has_value());
            t.tick();
            BOOST_TEST(t.equip(own, 24) == 0);
            BOOST_TEST(t.entry(own, 16) == claymore);
            auto second = std::ranges::find_if(t.rows().item, [](gen::ItemRow const& row) {
                return row.entry == claymore && row.container == 0 && row.slot >= 23;
            });
            BOOST_TEST_REQUIRE((second != t.rows().item.end()));
            BOOST_TEST(t.equip(own, static_cast<std::uint8_t>(second->slot)) == 0); // both hands taken: the first's
            BOOST_TEST(t.entry(own, 15) == claymore);
            BOOST_TEST(t.entry(own, 16) == claymore);
            t.check();
        }
    });
}

BOOST_AUTO_TEST_CASE(no_room_for_the_hands)
{
    in_every_version([](Expansion expansion) {
        auto who = character();
        put(who.rows, 15, sword);
        put(who.rows, 16, shield);
        for (std::uint8_t s = 23; s < 39; ++s)
            put(who.rows, s, s == 30 ? claymore : shirt);
        Play t{expansion, std::move(who)};
        BOOST_TEST(t.equip(own, 30) == code(Refused::cannot_swap));
        BOOST_TEST(t.entry(own, 15) == sword);
        BOOST_TEST(t.entry(own, 16) == shield);
        BOOST_TEST(t.entry(own, 30) == claymore);
        // The main hand empty: the off hand takes the place the weapon leaves.
        BOOST_TEST(t.destroy(own, 15) == 0);
        BOOST_TEST(t.equip(own, 30) == 0);
        BOOST_TEST(t.entry(own, 15) == claymore);
        BOOST_TEST(t.entry(own, 30) == shield);
        t.check();
    });
}

BOOST_AUTO_TEST_CASE(why_an_item_is_not_worn)
{
    in_every_version([](Expansion expansion) {
        struct Case
        {
            std::int32_t entry;
            Refused error;
        };
        std::vector<Case> const cases{
            {ring_level, Refused::level},        {ring_mage, Refused::never},
            {ring_exalted, Refused::reputation}, {ring_smith, Refused::skill},
            {ring_spell, Refused::proficiency},  {plate_helm, Refused::proficiency},
            {cloth, Refused::not_equippable},    {arrow, Refused::not_equippable},
        };
        auto who = character();
        std::uint8_t slot = 23;
        for (auto const& c : cases)
            put(who.rows, slot++, c.entry);
        put(who.rows, 10, ring_unique);
        put(who.rows, 35, ring_unique);
        Play t{expansion, std::move(who)};
        auto const was = t.rows();
        slot = 23;
        for (auto const& c : cases)
            BOOST_TEST_CONTEXT(c.entry)
            {
                auto const guid = t.client.at(1, own, slot);
                BOOST_TEST(t.equip(own, slot) == code(c.error));
                BOOST_TEST(t.client.failures[0].item == guid);
                BOOST_TEST(t.client.failures[0].other == 0U);
                BOOST_TEST(int{t.client.failures[0].bag} == 0);
                BOOST_TEST(t.client.failures[0].detail == (c.error == Refused::level ? 10U : 0U));
                // Dropped where it does not go: its place first.
                BOOST_TEST(t.swap(own, 0, own, slot) ==
                           code(c.entry == plate_helm ? Refused::proficiency : Refused::wrong_slot));
                ++slot;
            }
        BOOST_TEST(t.equip(own, 35) == code(expansion == Expansion::classic ? Refused::not_equippable
                                                                          : Refused::unique_worn));
        BOOST_TEST(t.swap(own, 10, own, 35) == 0); // in the other's place
        BOOST_TEST(t.swap(own, 10, own, 35) == 0);
        t.check();
        BOOST_TEST((t.rows() == was));

        // Its rank with the faction, then its standing: exalted from 42 000.
        t.rows().character_reputation = {{.faction_id = 72, .standing = 41999}};
        BOOST_TEST(t.equip(own, 25) == code(Refused::reputation));
        t.rows().character_reputation[0].standing += 1;
        BOOST_TEST(t.equip(own, 25) == 0);
    });
}

BOOST_AUTO_TEST_CASE(what_the_character_is_doing_refuses)
{
    in_every_version([](Expansion expansion) {
        auto who = character();
        put(who.rows, 3, shirt);
        put(who.rows, 15, sword);
        put(who.rows, 23, blade);
        put(who.rows, 24, herb, 9);
        put(who.rows, 25, ring_boe);
        Play t{expansion, std::move(who)};
        auto const flags = t.field(Field::UNIT_FIELD_FLAGS);
        // In a fight: the hands alone: the item is named, no bag.
        t.set(Field::UNIT_FIELD_FLAGS, flags | 0x80000);
        BOOST_TEST(t.swap(own, 30, own, 3) == code(Refused::not_in_combat));
        BOOST_TEST(int{t.client.failures[0].bag} == 0);
        BOOST_TEST(t.equip(own, 25) == code(Refused::not_in_combat));
        BOOST_TEST(t.destroy(own, 3) == code(Refused::not_in_combat));
        BOOST_TEST(t.equip(own, 23) == 0);
        BOOST_TEST(t.swap(own, 31, own, 24) == 0);
        // Stunned, or leaving: nothing worn moves; the bags do.
        t.set(Field::UNIT_FIELD_FLAGS, flags | 0x40000);
        BOOST_TEST(t.equip(own, 23) == code(Refused::stunned));
        BOOST_TEST(t.store(own, 15, own) == code(Refused::stunned));
        BOOST_TEST(t.swap(own, 24, own, 31) == 0);
        t.set(Field::UNIT_FIELD_FLAGS, flags);
        // Dead: nothing.
        t.set(Field::UNIT_FIELD_HEALTH, 0);
        BOOST_TEST(t.swap(own, 30, own, 24) == code(Refused::dead));
        BOOST_TEST(t.equip(own, 23) == code(Refused::dead));
        BOOST_TEST(t.split(own, 24, own, 30, 2) == code(Refused::dead));
        BOOST_TEST(t.store(own, 24, own) == code(Refused::dead));
        t.check();
    });
}

BOOST_AUTO_TEST_CASE(the_bags)
{
    in_every_version([](Expansion expansion) {
        auto who = character();
        put(who.rows, 19, bag6);              // 1000
        put(who.rows, 20, herb_bag);          // 1001
        put(who.rows, 1, shirt, 1, 1000);     // 1002
        put(who.rows, 4, cloth, 5, 1000);     // 1003
        put(who.rows, 5, cloth, 3, 1000);     // 1004
        put(who.rows, 23, bag4);              // 1005
        put(who.rows, 24, herb, 4);           // 1006
        put(who.rows, 25, quiver);            // 1007
        put(who.rows, 26, pouch);             // 1008
        put(who.rows, 27, arrow, 200);        // 1009
        put(who.rows, 28, a_key);               // 1010
        Play t{expansion, std::move(who)};
        // A bag with something in it stays in its slots, and never goes into itself; an empty one goes anywhere.
        BOOST_TEST(t.swap(own, 30, own, 19) == code(Refused::bag_in_bag));
        BOOST_TEST(t.swap(19, 0, own, 19) == code(Refused::bag_in_bag));
        BOOST_TEST(int{t.client.failures[0].bag} == 19);
        BOOST_TEST(t.swap(own, 19, 19, 1) == code(Refused::bag_in_bag));
        BOOST_TEST(t.destroy(own, 19) == code(Refused::not_empty));
        BOOST_TEST(t.store(own, 19, 19) == code(Refused::bag_in_bag));
        BOOST_TEST(t.swap(20, 0, own, 20) == code(Refused::bag_in_bag));
        // A special bag: its own things.
        BOOST_TEST(t.swap(20, 0, own, 27) == code(Refused::wrong_bag));
        BOOST_TEST(int{t.client.failures[0].bag} == 20);
        BOOST_TEST(t.store(own, 27, 20) == code(Refused::wrong_bag));
        BOOST_TEST(t.swap(20, 0, own, 24) == 0);
        t.check();
        // To another slot: what is in it goes along, untold.
        BOOST_TEST(t.swap(own, 21, own, 19) == 0);
        BOOST_TEST(t.entry(21, 4) == cloth);
        BOOST_TEST(t.entry(own, 19) == 0);
        BOOST_TEST(t.client.blocks == std::vector<std::string>{"values 1"}, boost::test_tools::per_element());
        t.check();
        // Against another, both in their slots; then against an empty one of the backpack: what it held goes in that one,
        // from its first place.
        BOOST_TEST(t.swap(own, 20, own, 21) == 0);
        BOOST_TEST(t.entry(20, 4) == cloth);
        BOOST_TEST(t.entry(21, 0) == herb);
        t.check();
        BOOST_TEST(t.swap(own, 20, own, 23) == 0);
        BOOST_TEST(t.entry(own, 20) == bag4);
        BOOST_TEST(t.entry(own, 23) == bag6);
        BOOST_TEST(t.entry(20, 0) == shirt);
        BOOST_TEST(t.count(20, 1) == 5);
        BOOST_TEST(t.count(20, 2) == 3);
        t.check();
        // The same the other way: the full one dropped on the empty one. Then one too small, one that does not take it.
        BOOST_TEST(t.swap(own, 23, own, 20) == 0);
        BOOST_TEST(t.entry(own, 20) == bag6);
        BOOST_TEST(t.count(20, 2) == 3);
        t.check();
        for (std::uint8_t s = 3; s < 5; ++s)
            BOOST_TEST(t.split(own, 27, 20, s, s) == 0);
        BOOST_TEST(t.swap(own, 23, own, 20) == code(Refused::cannot_swap));
        BOOST_TEST(t.swap(own, 25, own, 20) == code(Refused::bag_in_bag));
        t.check();
        // One quiver or pouch at most; a fifth bag has no slot.
        BOOST_TEST(t.equip(own, 25) == 0);
        BOOST_TEST(t.entry(own, 19) == quiver);
        BOOST_TEST(t.equip(own, 26) == code(Refused::one_quiver));
        BOOST_TEST(t.swap(own, 19, own, 26) == 0); // in its place
        BOOST_TEST(t.equip(own, 26) == code(Refused::one_pouch));
        BOOST_TEST(t.equip(own, 23) == 0);
        BOOST_TEST(t.entry(own, 22) == bag4);
        BOOST_TEST(t.equip(own, 26) == code(Refused::no_bag_slot));
        t.check();
        // The key ring: keys only, and they go there first.
        std::uint8_t const ring = expansion == Expansion::classic ? 81 : 86;
        BOOST_TEST(t.swap(own, ring, own, 27) == code(Refused::wrong_bag));
        BOOST_TEST(t.store(own, 28, own) == 0);
        BOOST_TEST(t.entry(own, ring) == a_key);
        t.check();
        // A bag named that is full refuses, the backpack having room; where it was already: freed.
        for (std::uint8_t s = 0; s < 4; ++s)
            if (t.entry(22, s) == 0)
                BOOST_TEST(t.split(own, 27, 22, s, 2U + s) == 0);
        BOOST_TEST(t.store(20, 0, 22) == code(Refused::bag_full));
        BOOST_TEST(t.store(20, 0, 20) == (expansion == Expansion::classic ? 59 : expansion == Expansion::tbc ? 82 : 83));
        t.check();
    });
}

BOOST_AUTO_TEST_CASE(an_item_is_destroyed_first_then_its_place_emptied)
{
    in_every_version([](Expansion expansion) {
        auto who = character();
        put(who.rows, 15, sword);
        put(who.rows, 23, herb, 9);
        put(who.rows, 24, totem);
        who.rows.item_enchantment.push_back({1000, 0, 60300, 0, 0});
        who.rows.item_enchantment.push_back({1002, 0, 60300, 0, 0});
        Play t{expansion, std::move(who)};
        auto const guid = t.client.at(1, own, 15);
        BOOST_TEST(t.destroy(own, 15) == 0);
        BOOST_TEST(t.client.destroyed == std::vector{guid}, boost::test_tools::per_element());
        auto const first = std::ranges::find(t.sent, Opcode::SMSG_DESTROY_OBJECT, &Sent::opcode);
        auto const then = std::ranges::find(t.sent, Opcode::SMSG_UPDATE_OBJECT, &Sent::opcode);
        BOOST_TEST((first < then && then != t.sent.end()));
        BOOST_TEST(t.rows().item.size() == 2U);
        BOOST_TEST(t.rows().item_enchantment.size() == 1U); // its own went with it
        BOOST_TEST(t.destroy(own, 23, 4) == 0);
        BOOST_TEST(t.count(own, 23) == 5);
        BOOST_TEST(t.destroy(own, 23, 200) == 0); // more than there is: all of it
        BOOST_TEST(t.entry(own, 23) == 0);
        BOOST_TEST(t.destroy(own, 24) == code(Refused::not_destroyable));
        BOOST_TEST(t.destroy(own, 23) == code(Refused::not_found));
        t.check();
    });
}

BOOST_AUTO_TEST_CASE(the_ammunition)
{
    in_every_version([](Expansion expansion) {
        auto who = character();
        put(who.rows, 23, arrow, 200);
        put(who.rows, 24, herb, 2);
        Play t{expansion, std::move(who)};
        auto const u32 = [](std::int32_t v) {
            Bytes b;
            for (unsigned i = 0; i < 4; ++i)
                b.push_back(static_cast<std::uint8_t>(static_cast<std::uint32_t>(v) >> (8 * i)));
            return b;
        };
        BOOST_TEST(t.ask(Opcode::CMSG_SET_AMMO, u32(arrow)) == 0);
        BOOST_TEST(t.client.word(1, Field::PLAYER_AMMO_ID) == static_cast<std::uint32_t>(arrow));
        BOOST_TEST((t.world->state(1, t.now)->rows.character_sheet->ammo_entry == std::optional{arrow}));
        BOOST_TEST((world::worn(t.m(), t.e()).ammunition != nullptr));
        BOOST_TEST(t.ask(Opcode::CMSG_SET_AMMO, u32(herb)) == code(Refused::only_ammo));
        BOOST_TEST(t.ask(Opcode::CMSG_SET_AMMO, u32(shirt)) == code(Refused::not_found));
        BOOST_TEST(t.ask(Opcode::CMSG_SET_AMMO, u32(0)) == 0);
        BOOST_TEST(t.client.word(1, Field::PLAYER_AMMO_ID) == 0U);
        BOOST_TEST(!t.world->state(1, t.now)->rows.character_sheet->ammo_entry.has_value());
        BOOST_TEST((world::worn(t.m(), t.e()).ammunition == nullptr));
    });
}

// A client that lies: refused, nothing moves, and one line in the log for all of it.
BOOST_AUTO_TEST_CASE(a_client_that_lies)
{
    in_every_version([](Expansion expansion) {
        auto who = character();
        put(who.rows, 19, bag4);
        put(who.rows, 23, herb, 9);
        put(who.rows, 39, cloth, 4); // in its bank
        put(who.rows, 5, shirt, 1, 1000); // past the end of its bag: a row kept, in no place
        Play t{expansion, std::move(who)};
        auto other = character(2);
        put(other.rows, 23, sword);
        t.enter(std::move(other));
        t.tick();
        auto const was = t.rows();
        auto const theirs = t.m(2).registry().get<world::Inventory>(t.e(2)).items[0].guid;

        std::uint8_t const buyback = expansion == Expansion::classic ? 70 : 75;
        for (std::uint8_t const slot : {buyback, std::uint8_t{151}, std::uint8_t{254}, std::uint8_t{255}})
            BOOST_TEST(t.swap(own, slot, own, 23) == code(Refused::wrong_slot), int{slot});
        BOOST_TEST(t.swap(19, 4, own, 23) == code(Refused::wrong_slot)); // the bag's end
        BOOST_TEST(t.swap(19, 36, own, 23) == code(Refused::wrong_slot));
        BOOST_TEST(t.swap(20, 0, own, 23) == code(Refused::wrong_slot)); // no bag there
        BOOST_TEST(t.swap(23, 0, own, 23) == code(Refused::wrong_slot)); // what is there is no bag
        BOOST_TEST(t.swap(0, 0, own, 23) == code(Refused::wrong_slot));
        BOOST_TEST(t.swap(own, 30, own, 200) == code(Refused::not_found));
        BOOST_TEST(t.swap(own, 30, 19, 5) == code(Refused::not_found));
        BOOST_TEST(t.swap(own, 30, own, 31) == code(Refused::not_found));
        BOOST_TEST(t.equip(0, 255) == code(Refused::not_found));
        BOOST_TEST(t.store(own, 23, 99) == code(Refused::wrong_slot));
        BOOST_TEST(t.split(own, 255, own, 30, 1) == code(Refused::not_found));
        BOOST_TEST(t.swap(own, 23, own, 23) != 0); // on itself
        // The bank without a banker, either way, by every request.
        BOOST_TEST(t.swap(own, 40, own, 23) == code(Refused::far_from_bank));
        BOOST_TEST(t.swap(own, 30, own, 39) == code(Refused::far_from_bank));
        BOOST_TEST(t.split(own, 39, own, 30, 1) == code(Refused::far_from_bank));
        BOOST_TEST(t.destroy(own, 39) == code(Refused::far_from_bank));
        BOOST_TEST(t.store(own, 39, own) == code(Refused::far_from_bank));
        BOOST_TEST(t.ask(Opcode::CMSG_AUTOBANK_ITEM, {own, 23}) == code(Refused::far_from_bank));
        BOOST_TEST(t.client.failures[0].item == t.client.at(1, own, 23));
        BOOST_TEST(t.ask(Opcode::CMSG_AUTOSTORE_BANK_ITEM, {own, 39}) == code(Refused::far_from_bank));
        // Another's item, by its GUID.
        Bytes body(9);
        for (unsigned i = 0; i < 8; ++i)
            body[i] = static_cast<std::uint8_t>(theirs >> (8 * i));
        body[8] = 15;
        BOOST_TEST(t.ask(Opcode::CMSG_AUTOEQUIP_ITEM_SLOT, body) == code(Refused::not_found));
        // A body of another size: not answered.
        BOOST_TEST(t.ask(Opcode::CMSG_SWAP_ITEM, {1, 2, 3}) == 0);
        BOOST_TEST(t.ask(Opcode::CMSG_DESTROYITEM, {}) == 0);
        // A bag with a row in no place: it stays where it is, whatever is asked, or the store would refuse the write.
        BOOST_TEST(t.destroy(own, 19) == code(Refused::not_now));
        BOOST_TEST(t.swap(own, 20, own, 19) == 0);
        BOOST_TEST(t.swap(own, 19, own, 20) == 0);

        BOOST_TEST((t.rows() == was));
        t.log.flush();
        BOOST_TEST(std::ranges::count_if(t.notes, [](std::string const& line) {
            return line.contains("no real one does");
        }) == 1);
        BOOST_TEST(t.m(2).registry().get<world::Inventory>(t.e(2)).items.size() == 1U);
    });
}

BOOST_AUTO_TEST_CASE(a_flood_of_splits_leaves_the_reserve_to_the_others)
{
    auto who = character();
    put(who.rows, 23, herb, 20);
    Play t{Expansion::tbc, std::move(who)};
    auto const left = t.ids_left();
    for (int i = 0; i < 400; ++i) // split, and merged again
    {
        t.post(Opcode::CMSG_SPLIT_ITEM, {own, 23, own, 24, 1});
        t.post(Opcode::CMSG_SWAP_ITEM, {own, 23, own, 24});
    }
    t.tick();
    BOOST_TEST(left - t.ids_left() == 40U);
    BOOST_TEST(t.count(own, 23) == 20);
    BOOST_TEST(t.rows().item.size() == 1U);
    BOOST_TEST(std::ranges::count(t.client.failures, code(Refused::not_now), &client::InventoryFailure::error) == 360);
    t.check();
    t.now += 1s;
    BOOST_TEST(t.split(own, 23, own, 24, 1) == 0); // a second gives ten more
    t.check();
}

// Many things in one turn: its client is told once, of how it all ended.
BOOST_AUTO_TEST_CASE(all_that_is_done_in_a_turn_is_told_at_once)
{
    auto who = character();
    put(who.rows, 23, herb, 20);
    put(who.rows, 24, shirt);
    Play t{Expansion::tbc, std::move(who)};
    t.post(Opcode::CMSG_SWAP_ITEM, {own, 3, own, 24});
    t.post(Opcode::CMSG_SPLIT_ITEM, {own, 23, own, 30, 5});
    t.post(Opcode::CMSG_SPLIT_ITEM, {own, 23, own, 31, 5});
    t.post(Opcode::CMSG_DESTROYITEM, {own, 31, 0, 0, 0, 0}); // born and gone: its client never hears of it
    t.tick();
    BOOST_TEST(t.client.destroyed.empty());
    BOOST_TEST(std::ranges::count(t.sent, Opcode::SMSG_UPDATE_OBJECT, &Sent::opcode) == 1);
    t.check();
}

BOOST_AUTO_TEST_CASE(items_and_money_are_given_and_taken_together)
{
    in_every_version([](Expansion expansion) {
        auto who = character();
        put(who.rows, 19, bag4);
        put(who.rows, 20, herb_bag);
        put(who.rows, 23, herb, 15);
        for (std::uint8_t s = 25; s < 39; ++s)
            put(who.rows, s, shirt);
        Play t{expansion, std::move(who)};
        auto const gain = [&](std::int32_t entry, std::uint32_t count) { return t.gain(entry, count); };

        // Bought: on the stack it has, then in the bag made for them; the money in the same difference.
        auto got = t.settle({{}, {gain(herb, 30)}, -40});
        BOOST_TEST_REQUIRE(got.has_value());
        BOOST_TEST_REQUIRE(got->size() == 3U);
        BOOST_TEST(!(*got)[0].born);
        BOOST_TEST((*got)[0].count == 5U);
        BOOST_TEST(t.count(own, 23) == 20);
        BOOST_TEST(t.count(20, 0) == 20);
        BOOST_TEST(t.count(20, 1) == 5);
        t.tick();
        BOOST_TEST(t.client.word(1, Field::PLAYER_FIELD_COINAGE) == 60U);
        t.check();
        BOOST_TEST(t.world->state(1, t.now)->progress.money == 60);

        // Refused: nothing of it is done.
        auto const was = t.rows();
        auto const refused = [&](Deal const& deal) {
            auto const answer = t.settle(deal);
            BOOST_TEST_REQUIRE(!answer.has_value());
            return answer.error().error;
        };
        BOOST_TEST((refused({{}, {gain(cloth, 1)}, -61}) == Refused::no_money));
        BOOST_TEST((refused({{}, {}, std::numeric_limits<std::int64_t>::min()}) == Refused::no_money));
        BOOST_TEST((refused({{}, {}, std::numeric_limits<std::int32_t>::max()}) == Refused::too_much_money));
        BOOST_TEST((refused({{}, {gain(shirt, 6)}, 5}) == Refused::full)); // five places are free
        BOOST_TEST((refused({{}, {gain(shirt, 2'000'000'000)}, 5}) == Refused::full));
        BOOST_TEST((refused({{}, {gain(relic_one, 2)}, 0}) == Refused::too_many));
        BOOST_TEST((refused({{{424242, 1}}, {}, 5}) == Refused::not_found));
        BOOST_TEST((refused({{{1002, 21}}, {}, 5}) == Refused::split_too_many));
        BOOST_TEST(!world::fresh(t.m(), 424242, 1).has_value());
        BOOST_TEST((t.rows() == was));
        BOOST_TEST(t.world->state(1, t.now)->progress.money == 60);

        // Sold and given at once: the place it leaves is free for what comes. Bound when picked up; one at most.
        BOOST_TEST(t.settle({{}, {gain(shirt, 5)}, 0}).has_value());
        BOOST_TEST((refused({{}, {gain(relic_one, 1)}, 0}) == Refused::full));
        got = t.settle({{{1003, 0}}, {gain(relic_one, 1)}, 7});
        BOOST_TEST_REQUIRE(got.has_value());
        BOOST_TEST(t.entry(own, 25) == relic_one);
        BOOST_TEST(t.at(own, 25)->flags == 1);
        BOOST_TEST((refused({{{1004, 0}}, {gain(relic_one, 1)}, 0}) == Refused::too_many));
        // One like another, with what was on it (an item bought back: a new one).
        auto kept = gain(sword, 1);
        kept.like.durability = 3;
        kept.enchantments.push_back({0, 0, 60300, 0, 0});
        got = t.settle({{{1004, 0}}, {kept}, 0});
        BOOST_TEST_REQUIRE((got.has_value() && got->size() == 1U));
        auto const id = static_cast<std::int64_t>((*got)[0].item);
        BOOST_TEST(id >= 5000);
        BOOST_TEST(std::ranges::count(t.rows().item_enchantment, id, &gen::ItemEnchantmentRow::item_id) == 1);
        t.tick();
        t.check();
        BOOST_TEST(t.client.word(t.client.at(1, own, 26), Field::ITEM_FIELD_DURABILITY) == 3U);
        BOOST_TEST(t.client.word(1, Field::PLAYER_FIELD_COINAGE) == 67U);
    });
}

// Thousands of requests at random, honest and not, in the three versions; the map falls now and then (ItemsPlay.h).
BOOST_AUTO_TEST_CASE(at_random_nothing_is_lost_nor_made)
{
    in_every_version([](Expansion expansion) {
        Memory keeper;
        play_at_random(expansion, keeper, 5000);
    });
}

BOOST_AUTO_TEST_SUITE_END()

// --- The bank ---

BOOST_AUTO_TEST_SUITE(the_bank)

BOOST_AUTO_TEST_CASE(it_is_open_where_it_was_opened)
{
    in_every_version([](Expansion expansion) {
        auto who = character();
        put(who.rows, 23, herb, 9);
        put(who.rows, 24, shirt);
        put(who.rows, 25, bag6);
        put(who.rows, 39, herb, 15); // in its bank
        who.progress.money = 5000;
        Play t{expansion, std::move(who)};
        t.tables->set_bank_prices(expansion, gamedata::Table<BankSlotPrice>{{{.id = 1, .cost = 1000}, {.id = 2, .cost = 10000}}});
        auto const buy = [&] { return t.ask(Opcode::CMSG_BUY_BANK_SLOT, Bytes{1, 0, 0, 0, 0, 0, 0, 0}); };
        auto const refused = [&]() -> int {
            auto const at = std::ranges::find(t.sent, Opcode::SMSG_BUY_BANK_SLOT_RESULT, &Sent::opcode);
            return at == t.sent.end() ? -1 : at->body[0];
        };
        BOOST_TEST(buy() == 0);
        BOOST_TEST(refused() == 2); // no banker
        BOOST_TEST(t.ask(Opcode::CMSG_AUTOBANK_ITEM, {own, 24}) == code(Refused::far_from_bank));

        t.command(".bank");
        auto const shown = std::ranges::find(t.sent, Opcode::SMSG_SHOW_BANK, &Sent::opcode);
        BOOST_TEST_REQUIRE((shown != t.sent.end()));
        BOOST_TEST((shown->body == Bytes{1, 0, 0, 0, 0, 0, 0, 0}));
        // On its kind first, then a free place.
        BOOST_TEST(t.ask(Opcode::CMSG_AUTOBANK_ITEM, {own, 23}) == 0);
        BOOST_TEST(t.count(own, 39) == 20);
        BOOST_TEST(t.count(own, 40) == 4);
        BOOST_TEST(t.ask(Opcode::CMSG_AUTOBANK_ITEM, {own, 24}) == 0);
        BOOST_TEST(t.entry(own, 41) == shirt);
        BOOST_TEST(t.swap(own, 30, own, 39) == 0);
        BOOST_TEST(t.ask(Opcode::CMSG_AUTOSTORE_BANK_ITEM, {own, 41}) == 0);
        BOOST_TEST(t.entry(own, 23) == shirt);
        t.check();
        // A bag, in a place that is bought.
        std::uint8_t const first = expansion == Expansion::classic ? 63 : 67;
        BOOST_TEST(t.swap(own, first, own, 25) == code(Refused::bank_slot_not_bought));
        BOOST_TEST(buy() == 0);
        BOOST_TEST(refused() == -1);
        BOOST_TEST((t.client.word(1, Field::PLAYER_BYTES_2) >> 16U & 0xFFU) == 1U);
        BOOST_TEST(t.client.word(1, Field::PLAYER_FIELD_COINAGE) == 4000U);
        BOOST_TEST(t.world->state(1, t.now)->rows.character_sheet->bank_bag_slots == 1);
        BOOST_TEST(t.swap(own, first, own, 25) == 0);
        BOOST_TEST(t.swap(first, 5, own, 23) == 0);
        BOOST_TEST(t.entry(first, 5) == shirt);
        BOOST_TEST(t.swap(own, static_cast<std::uint8_t>(first + 1), own, first) == code(Refused::bank_slot_not_bought));
        BOOST_TEST(buy() == 0);
        BOOST_TEST(refused() == 1); // too poor
        t.check();
        // It walks away: closed, and to be opened again.
        auto at = t.m().place(t.e());
        at.x += 20;
        t.m().put(t.e(), at);
        BOOST_TEST(t.swap(own, 31, own, 40) == code(Refused::far_from_bank));
        auto const closed = std::ranges::find(t.sent, Opcode::SMSG_SHOW_BANK, &Sent::opcode);
        BOOST_TEST_REQUIRE((closed != t.sent.end()));
        BOOST_TEST((closed->body == Bytes(8)));
        at.x -= 20;
        t.m().put(t.e(), at);
        BOOST_TEST(t.swap(own, 31, own, 40) == code(Refused::far_from_bank));
        t.check();
    });
}

BOOST_AUTO_TEST_CASE(it_is_full)
{
    in_every_version([](Expansion expansion) {
        auto who = character();
        put(who.rows, 23, herb, 9);
        std::uint8_t const end = expansion == Expansion::classic ? 63 : 67;
        for (std::uint8_t s = 39; s < end; ++s)
            put(who.rows, s, s == 50 ? herb : shirt, s == 50 ? 15 : 1);
        Play t{expansion, std::move(who)};
        t.command(".bank");
        auto const was = t.rows();
        BOOST_TEST(t.ask(Opcode::CMSG_AUTOBANK_ITEM, {own, 23}) == code(Refused::bank_full));
        BOOST_TEST((t.rows() == was)); // not even the part that had room
        t.check();
    });
}

BOOST_AUTO_TEST_SUITE_END()

// --- What a game master gives ---

BOOST_AUTO_TEST_SUITE(given)

BOOST_AUTO_TEST_CASE(an_item_is_added_by_its_number_or_its_link)
{
    in_every_version([](Expansion expansion) {
        auto who = character();
        put(who.rows, 23, herb, 15);
        Play t{expansion, std::move(who)};
        t.command(".additem 61004 30");
        BOOST_TEST(t.count(own, 23) == 20);
        BOOST_TEST(t.count(own, 24) == 20);
        BOOST_TEST(t.count(own, 25) == 5);
        auto const pushed = [&] { return std::ranges::count(t.sent, Opcode::SMSG_ITEM_PUSH_RESULT, &Sent::opcode); };
        BOOST_TEST(pushed() == 3);
        t.check();
        t.command(".additem |cffffffff|Hitem:38:0:0:0|h[Recruit's Shirt]|h|r");
        BOOST_TEST(t.entry(own, 26) == shirt);
        t.command(".additem |cffffffff|Hitem:38:0:0:0|h[Recruit's Shirt]|h|r 2");
        BOOST_TEST(t.entry(own, 28) == shirt);
        BOOST_TEST(pushed() == 2);
        // As many as there is room for; then none, and its client says why.
        t.command(".additem 38 50");
        BOOST_TEST(pushed() == 10);
        t.client.failures.clear();
        t.command(".additem 38");
        BOOST_TEST_REQUIRE(t.client.failures.size() == 1U);
        BOOST_TEST(int{t.client.failures[0].error} == code(Refused::full));
        for (auto const* const wrong : {".additem", ".additem 38 0", ".additem 38 -1", ".additem 38 5000", ".additem shirt", ".additem 38 1 1", ".additem 424242"})
        {
            auto const was = t.rows();
            t.command(wrong);
            BOOST_TEST((t.rows() == was));
            BOOST_TEST(std::ranges::count(t.sent, Opcode::SMSG_MESSAGECHAT, &Sent::opcode) == 1, wrong);
        }
        t.check();
    });
}

BOOST_AUTO_TEST_SUITE_END()

// --- What it begins with ---

BOOST_AUTO_TEST_SUITE(begins)

static gamedata::Table<gamedata::CharStartOutfit> outfits()
{
    gamedata::CharStartOutfit warrior{.id = 1, .race = 1, .class_id = 1};
    std::ranges::copy(std::array{38, 39, 25, 2362, 117, 159, 6948}, warrior.items.begin());
    gamedata::CharStartOutfit hunter{.id = 2, .race = 1, .class_id = 3};
    std::ranges::copy(std::array{38, 2512, 2101, 424242}, hunter.items.begin());
    return gamedata::Table{std::vector{warrior, hunter}};
}

static Character newborn(std::uint8_t class_id = 1)
{
    auto out = character();
    out.identity.class_id = class_id;
    out.rows.character_sheet->outfit_given = false;
    return out;
}

BOOST_AUTO_TEST_CASE(it_is_given_once_whatever_it_played)
{
    in_every_version([](Expansion expansion) {
        auto who = newborn();
        who.progress.played_total = 5000; // it came in before there were items
        Play t{expansion, character(2)};
        t.tables->set_outfits(expansion, outfits());
        t.client = {};
        t.enter(std::move(who));
        t.tick();
        BOOST_TEST(t.entry(own, 3) == shirt);
        BOOST_TEST(t.entry(own, 6) == 39);
        BOOST_TEST(t.entry(own, 15) == sword);
        BOOST_TEST(t.entry(own, 16) == shield);
        BOOST_TEST(t.at(own, 16)->flags == 1); // bound: worn
        BOOST_TEST(t.at(own, 15)->durability == 20);
        BOOST_TEST(t.entry(own, 23) == 117);
        BOOST_TEST(t.count(own, 23) == 4);
        BOOST_TEST(t.count(own, 24) == 2);
        BOOST_TEST(t.entry(own, 25) == 6948);
        BOOST_TEST(t.at(own, 25)->flags == 1);
        BOOST_TEST(t.rows().character_outfit.size() == 4U);
        BOOST_TEST(t.rows().character_sheet->outfit_given);
        BOOST_TEST(std::ranges::count(t.sent, Opcode::SMSG_UPDATE_OBJECT, &Sent::opcode) >= 1); // all of it with itself
        t.check();
        // Again: nothing more, even once it threw all away.
        auto const back = *t.world->state(1, t.now);
        t.client = {};
        t.enter(back);
        t.tick();
        BOOST_TEST(t.rows().item.size() == 7U);
        t.check();
        auto naked = back;
        naked.rows.item.clear();
        naked.rows.character_outfit.clear();
        t.client = {};
        t.enter(naked);
        t.tick();
        BOOST_TEST(t.rows().item.empty());
    });
}

BOOST_AUTO_TEST_CASE(the_arrows_are_in_the_quiver_and_what_is_not_known_is_said)
{
    in_every_version([](Expansion expansion) {
        Play t{expansion, character(2)};
        t.tables->set_outfits(expansion, outfits());
        t.client = {};
        t.enter(newborn(3));
        t.tick();
        BOOST_TEST(t.entry(own, 19) == quiver);
        BOOST_TEST(t.entry(19, 0) == arrow);
        BOOST_TEST(t.count(19, 0) == 200);
        BOOST_TEST(t.client.word(1, Field::PLAYER_AMMO_ID) == static_cast<std::uint32_t>(arrow));
        BOOST_TEST((world::worn(t.m(), t.e()).ammunition != nullptr));
        t.log.flush();
        BOOST_TEST(std::ranges::count_if(t.notes, [](std::string const& line) { return line.contains("1 kinds are not known"); }) == 1);
        t.check();
    });
}

// What it had before (a game master's gift) stays where it is, and what it begins with goes beside.
BOOST_AUTO_TEST_CASE(what_it_had_already_stays)
{
    Play t{Expansion::tbc, character(2)};
    t.tables->set_outfits(Expansion::tbc, outfits());
    auto who = newborn();
    put(who.rows, 15, claymore);
    put(who.rows, 23, herb, 3);
    t.client = {};
    t.enter(std::move(who));
    t.tick();
    BOOST_TEST(t.entry(own, 15) == claymore);
    BOOST_TEST(t.entry(own, 16) == 0); // both hands are on it
    BOOST_TEST(t.entry(own, 23) == herb);
    BOOST_TEST(t.rows().item.size() == 9U);
    t.check();
}

// Without the numbers of the items to come, without the cards, without the client's data: not given, not said to be, and given later.
BOOST_AUTO_TEST_CASE(it_waits_for_what_it_takes)
{
    in_every_version([](Expansion expansion) {
        Play t{expansion, character(2), 0};
        t.tables->set_outfits(expansion, outfits());
        t.client = {};
        t.enter(newborn());
        for (int i = 0; i < 30; ++i)
            t.tick();
        BOOST_TEST(t.rows().item.empty());
        BOOST_TEST(!t.rows().character_sheet->outfit_given);
        t.world->give_item_ids(7000, 7003); // too few
        for (int i = 0; i < 15; ++i)
            t.tick();
        BOOST_TEST(t.rows().item.empty());
        BOOST_TEST(t.ids_left() == 4U);
        t.world->give_item_ids(8000, 9000);
        for (int i = 0; i < 15; ++i)
            t.tick();
        BOOST_TEST(t.rows().item.size() == 7U);
        BOOST_TEST(t.rows().character_sheet->outfit_given);
        t.check();

        Play without{expansion, newborn()};
        BOOST_TEST(!without.rows().character_sheet->outfit_given);
        without.tables->set_outfits(expansion, outfits());
        without.tables->set_item_cards(expansion, {});
        without.enter(newborn());
        BOOST_TEST(!without.rows().character_sheet->outfit_given);
    });
}

BOOST_AUTO_TEST_SUITE_END()

// --- What is known of the items ---

BOOST_AUTO_TEST_SUITE(cards_of_items)

static Bytes question(std::uint32_t entry, std::size_t size = 4)
{
    Bytes body(size, 0);
    for (std::size_t i = 0; i < 4; ++i)
        body[i] = static_cast<std::uint8_t>(entry >> (8 * i));
    return body;
}
static std::vector<Bytes> answers(Play const& t, Opcode opcode)
{
    std::vector<Bytes> out;
    for (auto const& one : t.sent)
        if (one.opcode == opcode)
            out.push_back(one.body);
    return out;
}

BOOST_AUTO_TEST_CASE(an_item_is_told_whole_and_one_that_is_not_is_said)
{
    in_every_version([](Expansion expansion) {
        Play t{expansion, character()};
        auto const size = expansion == Expansion::classic ? 12U : 4U;
        for (std::uint32_t const entry : {25U, 6948U, 70001U})
            t.post(Opcode::CMSG_ITEM_QUERY_SINGLE, question(entry, size));
        t.tick();
        auto const known = t.tables->item_cards(expansion);
        auto const told = answers(t, Opcode::SMSG_ITEM_QUERY_SINGLE_RESPONSE);
        BOOST_TEST_REQUIRE(told.size() == 3U);
        BOOST_TEST((told[0] == client::write_item_card(*known->find(25))));
        BOOST_TEST((told[1] == client::write_item_card(*known->find(6948))));
        BOOST_TEST((told[2] == client::write_no_item(70001)));
        t.post(Opcode::CMSG_ITEM_NAME_QUERY, question(25, 12));
        t.post(Opcode::CMSG_ITEM_NAME_QUERY, question(70001, 12));
        t.tick();
        auto const named = answers(t, Opcode::SMSG_ITEM_NAME_QUERY_RESPONSE);
        BOOST_TEST_REQUIRE(named.size() == 2U);
        BOOST_TEST((named[0] == client::write_item_name(25, "Worn Shortsword", 21)));
        BOOST_TEST((named[1] == client::write_no_item(70001)));
        // Not a question.
        t.post(Opcode::CMSG_ITEM_QUERY_SINGLE, {25, 0});
        t.post(Opcode::CMSG_ITEM_NAME_QUERY, question(25));
        t.tick();
        BOOST_TEST(answers(t, Opcode::SMSG_ITEM_QUERY_SINGLE_RESPONSE).empty());
    });
}

BOOST_AUTO_TEST_CASE(the_same_item_asked_in_a_burst_is_bounded)
{
    Play t{Expansion::tbc, character()};
    auto const ask = [&](std::uint32_t entry, int times) {
        for (int i = 0; i < times; ++i)
            t.post(Opcode::CMSG_ITEM_QUERY_SINGLE, question(entry));
        t.tick();
        return answers(t, Opcode::SMSG_ITEM_QUERY_SINGLE_RESPONSE).size();
    };
    BOOST_TEST(ask(25, 900) == 101U);
    BOOST_TEST(ask(6948, 1) == 1U); // another, never asked, at once
    t.now += 2s;
    BOOST_TEST(ask(25, 900) == 44U);
}

// Without the cards: the items are there and kept, none moves, and every question has its answer.
BOOST_AUTO_TEST_CASE(without_cards)
{
    in_every_version([](Expansion expansion) {
        auto who = character();
        put(who.rows, 3, shirt);
        put(who.rows, 23, herb, 20);
        put(who.rows, 19, bag4);
        put(who.rows, 0, cloth, 2, 1002);
        Play t{expansion, std::move(who)};
        t.tables->set_item_cards(expansion, {});
        t.world->set_tables(std::make_shared<Tables>());
        auto const was = t.rows();
        auto const mine = t.client.at(1, own, 3);
        BOOST_TEST(mine != 0U);
        BOOST_TEST(t.swap(own, 30, own, 3) == code(Refused::not_now));
        BOOST_TEST((t.client.failures[0].item == mine || t.client.failures[0].other == mine)); // it is set free
        BOOST_TEST(t.equip(own, 23) == code(Refused::not_now));
        BOOST_TEST(t.split(own, 23, own, 30, 2) == code(Refused::not_now));
        BOOST_TEST(t.destroy(own, 23) == code(Refused::not_now));
        t.command(".additem 38");
        t.post(Opcode::CMSG_ITEM_QUERY_SINGLE, question(25, expansion == Expansion::classic ? 12 : 4));
        t.tick();
        BOOST_TEST(answers(t, Opcode::SMSG_ITEM_QUERY_SINGLE_RESPONSE).size() == 1U);
        BOOST_TEST((t.rows() == was));
        // And comes in again without them: what it wears is seen.
        auto const back = *t.world->state(1, t.now);
        BOOST_TEST((back.rows.item == was.item));
        t.client = {};
        t.enter(back);
        t.tick();
        BOOST_TEST(t.client.at(1, own, 3) != 0U);
        BOOST_TEST((t.rows().item == was.item));
    });
}

BOOST_AUTO_TEST_SUITE_END()
