// SPDX-License-Identifier: MIT
// The items of the characters: made, moved, given, destroyed, never lost and never twice; and the numbers they have.
#include "Played.h"

#include "vault/db/Ids.h"
#include "vault/db/Items.h"

#include <cm/link/msg/RowOps.h>
#include <cm/store/Migrations.h>
#include <cm/store/Units.h>

#include <algorithm>
#include <limits>

using namespace cm;
using namespace cm::vault;
using namespace cm::vault::test;

namespace
{

struct Bags : Play
{
    Epoch m = taken(maria);
    Epoch b = taken(bob);
    std::int64_t first = numbers(100); // of the map `here`

    std::int64_t numbers(std::uint32_t count, MapOf const& map = here)
    {
        auto const range = reserve_ids(*db, map.process, msg::ReserveKind::item, count, now);
        BOOST_REQUIRE(range.has_value());
        BOOST_REQUIRE((range->result == msg::IdResult::ok));
        return static_cast<std::int64_t>(range->first);
    }
    static gen::ItemRow item(std::int64_t id, std::int16_t slot, std::int32_t entry = 25, std::int32_t count = 1, std::int64_t bag = 0)
    {
        gen::ItemRow out;
        out.item_id = id;
        out.slot = slot;
        out.entry = entry;
        out.stack_count = count;
        out.container = bag;
        return out;
    }
    static msg::WriteEntry with(msg::WriteEntry write, std::vector<gen::ItemRow> items)
    {
        (write.difference.full_state ? write.difference.state.item : write.difference.changes.item.put) = std::move(items);
        return write;
    }
    msg::WriteEntry of_maria(Seq seq, std::vector<gen::ItemRow> items, std::int64_t money = 0) const
    {
        return with(write(maria, m, seq, money), std::move(items));
    }
    msg::WriteEntry of_bob(Seq seq, std::vector<gen::ItemRow> items, std::int64_t money = 0) const
    {
        return with(write(bob, b, seq, money), std::move(items));
    }
    void applied(msg::WriteEntry const& write)
    {
        auto const answer = one(write);
        BOOST_REQUIRE_MESSAGE((answer.verdict == Verdict::applied), answer.why);
    }
    // Nothing of it is kept: the character is set aside, and can be played again afterwards.
    void refused(msg::WriteEntry write, std::string_view because)
    {
        BOOST_TEST_CONTEXT(because)
        {
            auto const items = all();
            auto const before = lease(write.character);
            write.difference.changes.character_progress.row.money += 1;
            auto const answer = one(write);
            BOOST_TEST((answer.verdict == Verdict::invalid));
            BOOST_TEST(answer.why.contains(because), answer.why);
            BOOST_TEST((all() == items));
            BOOST_TEST(money(write.character) != write.difference.changes.character_progress.row.money);
            BOOST_TEST(lease(write.character).last_seq == before.last_seq);
            BOOST_TEST(lease(write.character).set_aside);
            BOOST_REQUIRE(put_back(*db, 3, write.character).has_value());
            BOOST_REQUIRE(db->exec("UPDATE character_lease SET process_id = ? WHERE character_id = ?", to_db(here.process), write.character).has_value());
        }
    }
    // Where each is: all of them, on the disk.
    std::map<std::int64_t, Item> all()
    {
        std::map<std::int64_t, Item> out;
        std::vector<std::int64_t> ids;
        BOOST_REQUIRE(store::each_row(db->query("SELECT item_id FROM item"), [&](store::Statement const& row) { ids.push_back(row.int64(0)); }).has_value());
        for (auto const id : ids)
            out[id] = find_item(*db, id).value().value();
        return out;
    }
    std::optional<ItemPlace> place(std::int64_t id)
    {
        auto const found = find_item(*db, id).value();
        return found ? std::optional{found->place} : std::nullopt;
    }
    static ItemPlace at(std::uint32_t character, std::int64_t slot, std::int64_t bag = 0) { return {{HolderKind::character, character, 3}, bag, slot}; }
    gen::ItemRows of(std::uint32_t character) { return read_items(*db, {HolderKind::character, character, 3}).value(); }
};

} // namespace

namespace cm::vault
{
static bool operator==(Item const& a, Item const& b)
{
    return a.place == b.place && a.entry == b.entry && a.count == b.count;
}
} // namespace cm::vault

BOOST_FIXTURE_TEST_SUITE(items, Bags)

BOOST_AUTO_TEST_CASE(made_moved_and_destroyed)
{
    applied(of_maria(1, {item(first, 0), item(first + 1, 1)}));
    BOOST_TEST((place(first) == at(maria, 0)));

    // Two change places in one write; a third was made and destroyed since the last one.
    auto swap = of_maria(2, {item(first, 1, 25), item(first + 1, 0, 26)});
    swap.difference.changes.item.deleted = {{first + 50}};
    applied(swap);
    BOOST_TEST((place(first) == at(maria, 1)));
    BOOST_TEST((place(first + 1) == at(maria, 0)));

    auto gone = of_maria(3, {});
    gone.difference.changes.item.deleted = {{first}};
    applied(gone);
    BOOST_TEST(!place(first));

    // The whole character: what it does not list is gone, and its place free for another.
    applied(with(whole(maria, m, 5, 0), {item(first + 2, 0), item(first + 3, 7)}));
    BOOST_TEST(!place(first + 1));
    BOOST_TEST((place(first + 2) == at(maria, 0)));
    BOOST_TEST(count("item") == 2);
    BOOST_TEST(of(bob).empty());
}

// Everything an item has, in a bag and in the bank as elsewhere: read as it was written.
BOOST_AUTO_TEST_CASE(what_is_written_is_what_is_read)
{
    auto all_of_it = with(whole(maria, m, 1, 5), {item(first, 19, 4500), item(first + 1, 0, 118, 20, first), item(first + 2, 39), item(first + 3, 67, 21841)});
    auto& state = all_of_it.difference.state;
    state.item.push_back({.container = first + 3, .slot = 35, .item_id = first + 4, .entry = 40384, .stack_count = 1, .flags = (1LL << 32) - 1, .durability = 120,
        .random_property = -41, .suffix_factor = 1234, .creator_id = 7, .gift_creator_id = 8, .text_id = 4'000'000'000, .duration_s = 3600, .played_time_s = 12});
    state.item_enchantment = {{first + 2, 0, 3789, 0, 0}, {first + 2, 1, 2928, 1'800'000, 60}, {first + 4, 2, 3532, 0, 0}};
    state.item_spell_charge = {{first + 1, 0, -1}, {first + 1, 4, 3}};
    state.item_gift = {{first + 4, 5042, 1}};
    state.item_loot = {{first, 0, 0, 123, 0, 0}, {first, 1, 7973, 2, -5, 9}};
    msg::rows::sort(state);
    applied(all_of_it);
    auto const image = loaded(maria, m);
    BOOST_REQUIRE((image.result == msg::LoadResult::ok));
    BOOST_TEST((image.image.rows == state));
    BOOST_TEST(link::encode(image).has_value());
    BOOST_TEST((of(bob) == gen::ItemRows{}));
    // One alone, with what belongs to it only.
    auto const alone = read_items(*db, {HolderKind::character, maria, 3}, first + 4).value();
    BOOST_TEST(alone.item.size() == 1U);
    BOOST_TEST(alone.item_enchantment.size() == 1U);
    BOOST_TEST(alone.item_gift.size() == 1U);
    BOOST_TEST(alone.item_loot.empty());
    BOOST_TEST(alone.item_spell_charge.empty());

    // What changed, as a map computes it: the same thing in the end.
    auto now_has = state;
    std::erase_if(now_has.item, [&](auto const& row) { return row.item_id == first + 1; });
    now_has.item_spell_charge.clear();
    std::ranges::find(now_has.item, first + 2, &gen::ItemRow::item_id)->slot = 40;
    now_has.item_enchantment = {{first + 2, 0, 3789, 0, 0}, {first + 4, 3, 1, 0, 0}};
    now_has.item_gift = {{first, 1, 2}, {first + 4, 5043, 1}};
    now_has.item_loot = {{first, 1, 7973, 1, -5, 9}};
    msg::rows::sort(now_has);
    msg::WriteEntry change{maria, m, 2, {}};
    change.difference.changes = msg::rows::difference(state, now_has);
    applied(change);
    BOOST_TEST((loaded(maria, m).image.rows == now_has));
    change.seq = 3;
    change.difference.changes = msg::rows::difference(now_has, state); // and back: item first + 1 has a number of this map's still
    applied(change);
    BOOST_TEST((loaded(maria, m).image.rows == state));
}

// The row of an item goes only when it is destroyed: what belongs to it stays, wherever it goes.
BOOST_AUTO_TEST_CASE(what_belongs_to_an_item_goes_with_it)
{
    auto made = of_maria(1, {item(first, 0), item(first + 1, 1)});
    made.difference.changes.item_enchantment = {{{first}}, {{first, 0, 2667, 0, 0}, {first, 2, 368, 0, 0}}};
    applied(made);
    applied(of_maria(2, {item(first, 1), item(first + 1, 0)}));
    BOOST_TEST(of(maria).item_enchantment.size() == 2U);
    applied(of_bob(1, {}));
    BOOST_REQUIRE((together({of_maria(3, {}), of_bob(2, {item(first, 3)})})[0].verdict == Verdict::applied));
    BOOST_TEST(of(maria).item_enchantment.empty());
    BOOST_TEST(of(bob).item_enchantment.size() == 2U);
    // The whole of him, with one left; then the item goes, and what belonged to it.
    auto one_left = with(whole(bob, b, 3, 0), {item(first, 3)});
    one_left.difference.state.item_enchantment = {{first, 0, 2667, 0, 0}};
    applied(one_left);
    BOOST_TEST(count("item_enchantment") == 1);
    auto gone = of_bob(4, {});
    gone.difference.changes.item.deleted = {{first}};
    gone.difference.changes.item_enchantment.replaced = {{first}}; // the map may say so too
    applied(gone);
    BOOST_TEST(count("item_enchantment") == 0);
}

BOOST_AUTO_TEST_CASE(what_a_write_may_not_do_with_items)
{
    applied(of_maria(1, {item(first, 0), item(first + 1, 19, 4500), item(first + 2, 0, 118, 5, first + 1), item(first + 3, 20, 4500)}));
    applied(of_bob(1, {item(first + 10, 0), item(first + 11, 19, 4500)}));
    auto const other_map = numbers(5, there);

    refused(of_maria(2, {item(first + 20, 5), item(999'999, 6)}), "999999: it does not exist, and this map was not given");
    refused(of_maria(2, {item(other_map, 5)}), "it does not exist, and this map was not given");
    refused(of_maria(2, {item(first + 10, 5)}), "somebody else has it");
    refused(of_maria(2, {item(first + 20, 0)}), "constraint"); // a place that is taken
    refused(of_maria(2, {item(first + 20, 5, 25, 1, -4)}), "in no possible place");

    auto wrong = of_maria(2, {});
    wrong.difference.changes.item.deleted = {{first + 10}};
    refused(wrong, "destroyed, and somebody else has it");
    wrong.difference.changes.item.deleted = {{999'999}};
    refused(wrong, "destroyed, and it does not exist");

    // Bags.
    refused(of_maria(2, {item(first + 20, 0, 25, 1, first + 40)}), "which the character does not have in its own slots");
    refused(of_maria(2, {item(first + 20, 0, 25, 1, first + 11)}), "which the character does not have in its own slots"); // Bob's
    refused(of_maria(2, {item(first + 20, 0, 25, 1, first + 2)}), "which the character does not have in its own slots");  // itself in a bag
    refused(of_maria(2, {item(first + 1, 0, 4500, 1, first + 1)}), "which the character does not have in its own slots"); // in itself
    refused(of_maria(2, {item(first + 1, 0, 4500, 1, first + 3)}), std::format("it goes with the item {} in it", first + 2));
    auto drop = of_maria(2, {});
    drop.difference.changes.item.deleted = {{first + 1}};
    refused(drop, std::format("it goes with the item {} in it", first + 2));
    auto whole_without_the_bag = with(whole(maria, m, 2, 0), {item(first + 2, 0, 118, 5, first + 1)});
    refused(whole_without_the_bag, "which the character does not have in its own slots");

    // What belongs to an item that is not the character's, or is destroyed.
    auto foreign = of_maria(2, {});
    foreign.difference.changes.item_enchantment.replaced = {{first + 10}};
    refused(foreign, "the character does not have it");
    foreign = of_maria(2, {});
    foreign.difference.changes.item_gift.put = {{first + 10, 1, 1}};
    refused(foreign, "the character does not have it");
    foreign = of_maria(2, {});
    foreign.difference.changes.item.deleted = {{first}};
    foreign.difference.changes.item_loot = {{{first}}, {{first, 0, 1, 1, 0, 0}}};
    refused(foreign, "the character does not have it");

    // A bag emptied into another one, then destroyed, in one write.
    auto moved = of_maria(2, {item(first + 2, 3, 118, 5, first + 3)});
    moved.difference.changes.item.deleted = {{first + 1}};
    applied(moved);
    BOOST_TEST((place(first + 2) == at(maria, 3, first + 3)));
}

BOOST_AUTO_TEST_CASE(what_a_version_does_not_have)
{
    constexpr MapOf old{.process = 5001, .realm = 1, .expansion = link::Expansion::classic};
    auto const ann = guid(make("Ann", 1));
    auto const epoch = taken(ann, old);
    auto const id = numbers(1, old);
    auto wrong = with(write(ann, epoch, 1, 1), {item(id, 0)});
    wrong.difference.changes.item.put[0].played_time_s = 5;
    auto const answer = one(wrong, old);
    BOOST_TEST((answer.verdict == Verdict::invalid));
    BOOST_TEST(answer.why.contains("item.played_time_s: not in this version"), answer.why);
}

BOOST_AUTO_TEST_CASE(a_trade_moves_items_and_makes_none)
{
    applied(of_maria(1, {item(first, 5), item(first + 1, 6, 118, 10), item(first + 2, 7, 99, 3)}, 500));
    applied(of_bob(1, {item(first + 3, 2, 118, 4)}, 100));
    // A sword and money, and six of her potions onto his.
    std::vector const trade{of_maria(2, {item(first + 1, 6, 118, 4)}, 400), of_bob(2, {item(first, 3), item(first + 3, 2, 118, 10)}, 200)};
    for (int i = 0; i < 2; ++i) // sent again: once only
        for (auto const& answer : together(trade))
            BOOST_REQUIRE_MESSAGE((answer.verdict == Verdict::applied), answer.why);
    BOOST_TEST((place(first) == at(bob, 3)));
    BOOST_TEST(count("item") == 4);
    BOOST_TEST(money(maria) + money(bob) == 600);

    // An enchantment that uses up what she has: said, and only what is said.
    auto cast = of_maria(3, {}, 400);
    cast.difference.changes.item.deleted = {{first + 2}};
    auto enchanted = of_bob(3, {}, 200);
    enchanted.difference.changes.item_enchantment = {{{first}}, {{first, 0, 2667, 0, 0}}};
    BOOST_TEST((together({cast, enchanted}, here, {{99, 3}})[1].verdict == Verdict::applied));
    BOOST_TEST(of(bob).item_enchantment.size() == 1U);

    // They exchange what is in the same place of each.
    BOOST_REQUIRE((one(of_maria(4, {item(first + 20, 3)}, 400)).verdict == Verdict::applied));
    BOOST_TEST((together({of_maria(5, {item(first, 3)}, 400), of_bob(4, {item(first + 20, 3)}, 200)})[0].verdict == Verdict::applied));
    BOOST_TEST((place(first) == at(maria, 3)));
    BOOST_TEST((place(first + 20) == at(bob, 3)));
}

BOOST_AUTO_TEST_CASE(a_trade_that_does_not_add_up)
{
    applied(of_maria(1, {item(first, 5, 118, 5), item(first + 1, 6, 99, 5), item(first + 2, 19, 4500), item(first + 3, 0, 30, 1, first + 2)}));
    applied(of_bob(1, {item(first + 4, 0, 31)}));
    Seq seq_m = 2;
    Seq seq_b = 2;
    auto const refused_trade = [&](msg::WriteEntry hers, msg::WriteEntry his, std::string_view because, std::vector<msg::ItemUnits> const& consumed = {}) {
        BOOST_TEST_CONTEXT(because)
        {
            auto const before = all();
            hers.seq = seq_m;
            his.seq = seq_b;
            auto const answers = together({hers, his}, here, consumed);
            auto const& wrong = answers[0].verdict == Verdict::invalid ? answers[0] : answers[1];
            BOOST_TEST((wrong.verdict == Verdict::invalid));
            BOOST_TEST(wrong.why.contains(because), wrong.why);
            BOOST_TEST((all() == before));
            for (auto const character : {maria, bob})
                BOOST_REQUIRE(db->exec("UPDATE character_lease SET process_id = ?, needs_full = 0, set_aside_at = NULL WHERE character_id = ?",
                                    to_db(here.process), character).has_value());
        }
    };
    auto const nothing_m = of_maria(0, {});
    auto const nothing_b = of_bob(0, {});
    refused_trade(nothing_m, of_bob(0, {item(first, 2, 118, 5), item(first + 20, 3, 118, 5)}), "of the items 118 they have together, 5 are made");
    refused_trade(nothing_m, of_bob(0, {item(first, 2, 118, 4)}), "of the items 118 they have together, 1 are lost");
    auto used = nothing_m;
    used.difference.changes.item.deleted = {{first + 1}};
    refused_trade(used, nothing_b, "of the items 99 they have together, 5 are lost");
    refused_trade(used, nothing_b, "of the items 99 they have together, 1 are lost", {{99, 4}});
    refused_trade(used, nothing_b, "of the items 99 they have together, 1 are made", {{99, 6}});
    refused_trade(nothing_m, of_bob(0, {item(first + 2, 19, 4500)}), "it goes with the item");
    refused_trade(of_maria(0, {item(first, 5, 118, 5)}), of_bob(0, {item(first, 2, 118, 5)}), "written twice");
    auto destroyed = nothing_m;
    destroyed.difference.changes.item.deleted = {{first}};
    refused_trade(destroyed, of_bob(0, {item(first, 2, 118, 5)}), "both written and destroyed");
    auto belongs = nothing_m;
    belongs.difference.changes.item_enchantment.replaced = {{first}};
    refused_trade(belongs, of_bob(0, {item(first, 2, 118, 5)}), "the character does not have it"); // his now
    // One who is not in it does not give.
    auto const carl = guid(make("Carl", 3, 9));
    applied(with(write(carl, taken(carl), 1, 0), {item(first + 30, 0)}));
    refused_trade(nothing_m, of_bob(0, {item(first + 30, 2)}), "somebody else has it");

    // Twice the same one, as if they were two.
    auto const twice = together({of_maria(2, {}), of_maria(3, {item(first, 5, 118, 5)})});
    BOOST_TEST((twice[1].verdict == Verdict::invalid));
    BOOST_TEST(twice[1].why.contains("twice"), twice[1].why);
    BOOST_REQUIRE(db->exec("UPDATE character_lease SET process_id = ?, needs_full = 0, set_aside_at = NULL", to_db(here.process)).has_value());

    // A bag with what is in it: that is fine.
    BOOST_TEST((together({of_maria(2, {}), of_bob(2, {item(first + 2, 19, 4500), item(first + 3, 0, 30, 1, first + 2)})})[0].verdict == Verdict::applied));
    BOOST_TEST((place(first + 3) == at(bob, 0, first + 2)));
}

BOOST_AUTO_TEST_CASE(a_trade_with_one_who_left_changes_nothing)
{
    applied(of_maria(1, {item(first, 5)}, 300));
    applied(of_bob(1, {}, 100));
    (void)taken(maria, there);
    auto const late = together({of_maria(2, {}, 200), of_bob(2, {item(first, 3)}, 200)});
    BOOST_TEST((late[0].verdict == Verdict::stale_epoch));
    BOOST_TEST((late[1] == Answer{.verdict = Verdict::gap, .last_applied = 1}));
    BOOST_TEST((place(first) == at(maria, 5)));
    applied(with(whole(bob, b, 3, 100), {}));
    BOOST_TEST(money(bob) == 100);
}

BOOST_AUTO_TEST_CASE(a_deleted_character_keeps_its_items)
{
    applied(of_maria(1, {item(first, 5)}));
    auto last = of_maria(2, {});
    last.difference.release = true;
    applied(last);
    BOOST_REQUIRE(delete_character(*db, 3, maria, now).has_value());
    BOOST_REQUIRE(restore_character(*db, 3, maria, rules).has_value());
    BOOST_TEST(of(maria).item.size() == 1U);
}

// --- Numbers ---

BOOST_AUTO_TEST_CASE(ranges_follow_each_other)
{
    BOOST_TEST(first == 1);
    BOOST_TEST(numbers(1) == 101);
    BOOST_TEST(numbers(msg::max_id_reserve, there) == 102);
    BOOST_TEST(numbers(5) == 102 + static_cast<std::int64_t>(msg::max_id_reserve));
    BOOST_TEST(in_reserve(*db, here.process, IdKind::item, 100).value());
    BOOST_TEST(in_reserve(*db, here.process, IdKind::item, 101).value());
    BOOST_TEST(!in_reserve(*db, here.process, IdKind::item, 102).value());
    BOOST_TEST(in_reserve(*db, there.process, IdKind::item, 102).value());
    BOOST_TEST(!in_reserve(*db, here.process, IdKind::pet, 5).value());
    BOOST_TEST(!in_reserve(*db, here.process, IdKind::item, 0).value());
    // Each kind has its own; none starts again, with whom it was given to gone.
    BOOST_TEST(reserve_ids(*db, here.process, msg::ReserveKind::pet, 3, now)->first == 1U);
    BOOST_TEST(reserve_ids(*db, here.process, msg::ReserveKind::corpse, 3, now)->last == 3U);
    BOOST_REQUIRE(forget_reserves(*db, here.process).has_value());
    BOOST_TEST(!in_reserve(*db, here.process, IdKind::item, 100).value());
    BOOST_TEST(in_reserve(*db, there.process, IdKind::item, 102).value());
    open();
    BOOST_TEST(numbers(1) == 107 + static_cast<std::int64_t>(msg::max_id_reserve));
}

BOOST_AUTO_TEST_CASE(a_kind_that_has_none_left)
{
    for (auto const count : {0U, msg::max_id_reserve + 1})
        BOOST_TEST((reserve_ids(*db, here.process, msg::ReserveKind::item, count, now)->result == msg::IdResult::not_allowed));
    auto const nearly = [&](IdKind kind, std::int64_t next) {
        BOOST_REQUIRE(db->upsert("high_mark", "kind", "next_value", kind, next).has_value());
    };
    nearly(IdKind::pet, 0xFFFF'FFFE); // two left
    BOOST_TEST((reserve_ids(*db, here.process, msg::ReserveKind::pet, 3, now)->result == msg::IdResult::exhausted));
    BOOST_TEST(reserve_ids(*db, here.process, msg::ReserveKind::pet, 2, now)->last == 0xFFFF'FFFFU);
    BOOST_TEST((reserve_ids(*db, here.process, msg::ReserveKind::pet, 1, now)->result == msg::IdResult::exhausted));
    nearly(IdKind::item, static_cast<std::int64_t>(msg::max_item_id));
    BOOST_TEST((reserve_ids(*db, here.process, msg::ReserveKind::item, 2, now)->result == msg::IdResult::exhausted));
    auto const last = numbers(1);
    BOOST_TEST(last == static_cast<std::int64_t>(msg::max_item_id));
    BOOST_TEST((reserve_ids(*db, here.process, msg::ReserveKind::item, 1, now)->result == msg::IdResult::exhausted));
    applied(of_maria(1, {item(last, 0)}));
    BOOST_TEST((place(last) == at(maria, 0)));
}

// --- The tables themselves ---

BOOST_AUTO_TEST_CASE(the_tables_hold_even_without_the_rules_above)
{
    applied(of_maria(1, {item(first, 0)}));
    auto const no = [&](std::string_view sql) {
        auto const done = db->exec(sql);
        BOOST_TEST_CONTEXT(sql)
        {
            BOOST_REQUIRE(!done.has_value());
            BOOST_TEST((done.error().kind == store::ErrorKind::constraint));
        }
    };
    no("INSERT INTO item (holder_kind, holder_id, realm_id, container, slot, item_id, entry, stack_count) VALUES (1, 999, 3, 0, 0, 77, 1, 1)");
    no(std::format("INSERT INTO item (holder_kind, holder_id, realm_id, container, slot, item_id, entry, stack_count) VALUES (1, {}, 2, 0, 0, 77, 1, 1)", bob));
    no(std::format("INSERT INTO item (holder_kind, holder_id, realm_id, container, slot, item_id, entry, stack_count) VALUES (1, {}, 3, 0, 0, {}, 1, 1)", bob, first));
    no(std::format("INSERT INTO item (holder_kind, holder_id, realm_id, container, slot, item_id, entry, stack_count) VALUES (1, {}, 3, 0, 0, 77, 1, 0)", bob));
    no("INSERT INTO item_enchantment (item_id, enchant_slot, enchantment_id) VALUES (77, 0, 1)");
    no(std::format("DELETE FROM item_holder WHERE holder_id = {}", maria));
}

// A server that has characters already: they can have items too.
BOOST_AUTO_TEST_CASE(characters_from_before_the_items)
{
    auto const older = cm::test::TempDir{"cm_vault_older"};
    std::unique_ptr<cm::test::ServerDatabase> other;
    store::Place where = older / "store.db";
    if (server)
    {
        other = std::make_unique<cm::test::ServerDatabase>(engine());
        where = other->options();
    }
    {
        auto before = schema();
        before.migrations.resize(2);
        auto on = server ? store::Database::connect(other->options()) : store::Database::open(older / "store.db");
        BOOST_REQUIRE(on.has_value());
        BOOST_REQUIRE(store::migrate(*on, before, {.binary_version = "older", .now = now, .backup = false}).has_value());
        BOOST_REQUIRE(on->exec("INSERT INTO realm (realm_id, expansion) VALUES (3, 2)").has_value());
        BOOST_REQUIRE(on->exec("INSERT INTO character_identity (character_id, realm_id, account_id, name, name_key, race, class, gender, skin, face, "
                               "hair_style, hair_color, facial_style, created_at) VALUES (5, 3, 1, 'Old', 'old', 1, 1, 0, 0, 0, 0, 0, 0, 1)").has_value());
    }
    auto opened = open_database(where, "test", now);
    BOOST_REQUIRE_MESSAGE(opened, (opened ? std::string{} : store::describe(opened.error())));
    BOOST_TEST(opened->migration.from == 2U);
    BOOST_TEST(opened->db.scalar_int64("SELECT realm_id FROM item_holder WHERE holder_kind = 1 AND holder_id = 5")->value_or(0) == 3);
}

BOOST_AUTO_TEST_SUITE_END()
