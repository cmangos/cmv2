// SPDX-License-Identifier: MIT
#include "game/client/packets/Trade.h"

#include "game/client/Version.h"

#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>

#include <algorithm>
#include <bitset>

namespace cm::client
{

namespace
{

constexpr std::uint8_t error_bag_full = 4;

bytes::Writer head(TradeStatus status)
{
    bytes::Writer w{13};
    w.u32(static_cast<std::uint32_t>(status));
    return w;
}

template <class T>
cm::expected<T, std::string> whole(bytes::Reader const& r, T const& value, char const* name)
{
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{name} + ": not its size");
    return value;
}

} // namespace

std::vector<std::uint8_t> write_trade_status(TradeStatus status)
{
    return std::move(head(status)).take();
}

std::vector<std::uint8_t> write_trade_begin(std::uint64_t other)
{
    auto w = head(TradeStatus::begin);
    w.u64(other);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_trade_open(std::uint32_t trade)
{
    auto w = head(TradeStatus::open);
    if (since(Expansion::tbc))
        w.u32(trade);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_trade_closed(std::uint8_t error, bool its_own)
{
    auto w = head(TradeStatus::closed);
    w.u32(error);
    // For a bag that is full the clients read 1 as "you", for all the others as "your partner".
    w.u8((error == error_bag_full) == its_own ? 1 : 0);
    w.u32(0);
    return std::move(w).take();
}

cm::expected<std::vector<std::uint8_t>, std::string> write_trade_offer(TradeOffer const& offer)
{
    std::bitset<trade_slots> told;
    for (auto const& item : offer.items)
    {
        if (item.slot >= trade_slots || told.test(item.slot))
            return cm::unexpected(std::string{"an offer: no such slot, or twice the same"});
        told.set(item.slot);
    }
    bytes::Writer w{32 + (73 * offer.items.size())};
    w.u8(offer.others ? 1 : 0);
    if (since(Expansion::tbc))
        w.u32(offer.trade);
    w.u32(offer.changes);
    w.u32(offer.version);
    w.u32(offer.money);
    w.u32(offer.spell);
    for (auto const& item : offer.items)
    {
        w.u8(item.slot);
        w.u32(item.entry);
        w.u32(item.display);
        w.u32(item.count);
        w.u32(item.wrapped ? 1 : 0);
        w.u64(item.wrapped_by);
        w.u32(item.enchantment);
        if (since(Expansion::tbc))
            for (auto const gem : item.gems)
                w.u32(gem);
        w.u64(item.made_by);
        w.u32(item.charges);
        w.u32(item.suffix);
        w.u32(item.random_property);
        w.u32(item.lock);
        w.u32(item.max_durability);
        w.u32(item.durability);
    }
    return std::move(w).take();
}

cm::expected<TradeOffer, std::string> read_trade_offer(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    TradeOffer offer;
    offer.others = r.u8() != 0;
    if (since(Expansion::tbc))
        offer.trade = r.u32();
    offer.changes = r.u32();
    offer.version = r.u32();
    offer.money = r.u32();
    offer.spell = r.u32();
    while (r.ok() && !r.at_end())
    {
        auto& item = offer.items.emplace_back();
        item.slot = r.u8();
        item.entry = r.u32();
        item.display = r.u32();
        item.count = r.u32();
        item.wrapped = r.u32() != 0;
        item.wrapped_by = r.u64();
        item.enchantment = r.u32();
        if (since(Expansion::tbc))
            for (auto& gem : item.gems)
                gem = r.u32();
        item.made_by = r.u64();
        item.charges = r.u32();
        item.suffix = r.u32();
        item.random_property = r.u32();
        item.lock = r.u32();
        item.max_durability = r.u32();
        item.durability = r.u32();
    }
    return whole(r, offer, "SMSG_TRADE_STATUS_EXTENDED");
}

cm::expected<TradeItemPlace, std::string> read_set_trade_item(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    TradeItemPlace out;
    out.slot = r.u8();
    out.from.bag = r.u8();
    out.from.slot = r.u8();
    return whole(r, out, "CMSG_SET_TRADE_ITEM");
}

cm::expected<std::uint8_t, std::string> read_clear_trade_item(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const slot = r.u8();
    return whole(r, slot, "CMSG_CLEAR_TRADE_ITEM");
}

cm::expected<std::uint32_t, std::string> read_set_trade_gold(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const gold = r.u32();
    return whole(r, gold, "CMSG_SET_TRADE_GOLD");
}

cm::expected<std::uint32_t, std::string> read_accept_trade(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const version = r.u32();
    return whole(r, version, "CMSG_ACCEPT_TRADE");
}

} // namespace cm::client
