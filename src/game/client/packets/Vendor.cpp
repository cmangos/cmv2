// SPDX-License-Identifier: MIT
#include "game/client/packets/Vendor.h"

#include "game/client/Version.h"

#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>

#include <algorithm>
#include <utility>

namespace cm::client
{

namespace
{

template <class T>
cm::expected<T, std::string> whole(bytes::Reader const& r, T value, char const* name)
{
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{name} + ": not its size");
    return value;
}

} // namespace

std::size_t max_vendor_rows() noexcept
{
    return since(Expansion::tbc) ? 150 : 128;
}

std::vector<std::uint8_t> write_vendor_list(std::uint64_t npc, std::span<const VendorRow> rows)
{
    rows = rows.first(std::min(rows.size(), max_vendor_rows()));
    bytes::Writer w{10 + 32 * rows.size()};
    w.u64(npc);
    w.u8(static_cast<std::uint8_t>(rows.size()));
    if (rows.empty())
        w.u8(0); // why: it has none
    for (auto const& row : rows)
    {
        w.u32(row.number);
        w.u32(row.item);
        w.u32(row.display);
        w.u32(row.stock);
        w.u32(row.price);
        w.u32(row.durability == 0 ? no_limit : row.durability);
        w.u32(row.lot);
        if (since(Expansion::tbc))
            w.u32(row.extended_cost);
    }
    return std::move(w).take();
}

cm::expected<std::vector<VendorRow>, std::string> read_vendor_list(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    static_cast<void>(r.u64());
    std::vector<VendorRow> rows(r.u8());
    if (rows.empty())
        static_cast<void>(r.u8());
    for (auto& row : rows)
    {
        row.number = r.u32();
        row.item = r.u32();
        row.display = r.u32();
        row.stock = r.u32();
        row.price = r.u32();
        row.durability = r.u32();
        if (row.durability == no_limit)
            row.durability = 0;
        row.lot = r.u32();
        if (since(Expansion::tbc))
            row.extended_cost = r.u32();
    }
    return whole(r, std::move(rows), "SMSG_LIST_INVENTORY");
}

cm::expected<Purchase, std::string> read_buy(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    Purchase p;
    p.npc = r.u64();
    p.item = r.u32();
    if (since(Expansion::wotlk))
    {
        p.number = r.u32();
        p.lots = r.u32();
    }
    else
        p.lots = r.u8();
    static_cast<void>(r.u8());
    return whole(r, p, "CMSG_BUY_ITEM");
}

cm::expected<Purchase, std::string> read_buy_in_slot(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    Purchase p;
    p.npc = r.u64();
    p.item = r.u32();
    if (since(Expansion::wotlk))
        p.number = r.u32();
    p.bag = r.u64();
    p.slot = r.u8();
    p.lots = since(Expansion::wotlk) ? r.u32() : r.u8();
    return whole(r, p, "CMSG_BUY_ITEM_IN_SLOT");
}

std::vector<std::uint8_t> write_buy(Purchase const& p)
{
    bool const later = since(Expansion::wotlk);
    bytes::Writer w{32};
    w.u64(p.npc);
    w.u32(p.item);
    if (later)
        w.u32(p.number);
    if (p.bag != 0)
    {
        w.u64(p.bag);
        w.u8(p.slot);
    }
    if (later)
        w.u32(p.lots);
    else
        w.u8(static_cast<std::uint8_t>(p.lots));
    if (p.bag == 0)
        w.u8(1);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_bought(std::uint64_t npc, std::uint32_t number, std::uint32_t stock, std::uint32_t count)
{
    bytes::Writer w{20};
    w.u64(npc);
    w.u32(number);
    w.u32(stock);
    w.u32(count);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_buy_failed(std::uint64_t npc, std::uint32_t number, BuyFailure why)
{
    bytes::Writer w{13};
    w.u64(npc);
    w.u32(number);
    w.u8(static_cast<std::uint8_t>(why));
    return std::move(w).take();
}

std::vector<std::uint8_t> write_item_push(ItemPush const& p)
{
    bytes::Writer w{45};
    w.u64(p.player);
    w.u32(p.from_npc ? 1 : 0);
    w.u32(p.made ? 1 : 0);
    w.u32(1); // a line of the chat
    w.u8(p.place.bag);
    w.u32(p.stacked ? no_limit : p.place.slot);
    w.u32(p.item);
    w.u32(p.suffix);
    w.u32(static_cast<std::uint32_t>(p.random_property));
    w.u32(p.count);
    if (since(Expansion::tbc))
        w.u32(p.total);
    return std::move(w).take();
}

cm::expected<Sale, std::string> read_sell(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    Sale s;
    s.npc = r.u64();
    s.item = r.u64();
    s.count = since(Expansion::wotlk) ? r.u32() : r.u8();
    return whole(r, s, "CMSG_SELL_ITEM");
}

std::vector<std::uint8_t> write_sell(Sale const& s)
{
    bytes::Writer w{20};
    w.u64(s.npc);
    w.u64(s.item);
    if (since(Expansion::wotlk))
        w.u32(s.count);
    else
        w.u8(static_cast<std::uint8_t>(s.count));
    return std::move(w).take();
}

std::vector<std::uint8_t> write_sold(std::uint64_t npc, std::uint64_t item, SellResult result)
{
    bytes::Writer w{17};
    w.u64(npc);
    w.u64(item);
    w.u8(static_cast<std::uint8_t>(result));
    return std::move(w).take();
}

cm::expected<Buyback, std::string> read_buyback(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    Buyback b;
    b.npc = r.u64();
    b.slot = r.u32();
    return whole(r, b, "CMSG_BUYBACK_ITEM");
}

cm::expected<Repair, std::string> read_repair(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    Repair p;
    p.npc = r.u64();
    p.item = r.u64();
    if (since(Expansion::tbc))
        p.from_guild = r.u8() != 0;
    return whole(r, p, "CMSG_REPAIR_ITEM");
}

std::vector<std::uint8_t> write_bank_slot_result(std::uint32_t why)
{
    bytes::Writer w{4};
    w.u32(why);
    return std::move(w).take();
}

} // namespace cm::client
