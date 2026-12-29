// SPDX-License-Identifier: MIT
// The two characters of Played.h, held by the same map, with things in their bags.
#pragma once

#include "Played.h"

#include "vault/db/Ids.h"
#include "vault/db/Items.h"

#include <cm/store/Units.h>

#include <map>
#include <optional>

namespace cm::vault
{

inline bool operator==(Item const& a, Item const& b)
{
    return a.place == b.place && a.entry == b.entry && a.count == b.count;
}

} // namespace cm::vault

namespace cm::vault::test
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
    static ItemPlace at_own(std::uint32_t character, std::int64_t slot, std::int64_t bag = 0) { return {{HolderKind::character, character, 3}, bag, slot}; }
    gen::ItemRows of(std::uint32_t character) { return read_items(*db, {HolderKind::character, character, 3}).value(); }
};

} // namespace cm::vault::test
