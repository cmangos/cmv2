// SPDX-License-Identifier: MIT
// The trade between two players.
//
//   CMSG_INITIATE_TRADE   u64 whom (read_npc_guid of Gossip.h reads it)
//   CMSG_BEGIN_TRADE, CMSG_BUSY_TRADE, CMSG_IGNORE_TRADE, CMSG_UNACCEPT_TRADE, CMSG_CANCEL_TRADE   nothing
//   CMSG_ACCEPT_TRADE     u32 the version of the other's offer that it saw
//   CMSG_SET_TRADE_ITEM   u8 slot of the trade, u8 bag, u8 slot of the bag
//   CMSG_CLEAR_TRADE_ITEM u8 slot of the trade
//   CMSG_SET_TRADE_GOLD   u32 all that it offers
//   SMSG_TRADE_STATUS     u32 status, then: begin, u64 the other; open, since 2.4.3, u32 the number of the trade; closed, u32 why (an
//                         inventory error), u8 whom it is about, u32 the item when it is a limit by category
//   SMSG_TRADE_STATUS_EXTENDED  u8 whose offer (0 its own, 1 the other's), since 2.4.3 u32 the number of the trade, u32 how many times its
//                         player's client changed it, u32 its version, u32 money, u32 spell cast on the other's last item, then each item:
//                         u8 slot, u32 entry, display, count, wrapped, u64 who wrapped it, u32 enchantment, since 2.4.3 3 x u32 gems,
//                         u64 who made it, u32 charges, suffix, random property, lock, durability at most, durability
//
// The clients check neither the side nor the slot, and write in their memory at that place: more than 1 or than 6 is refused here.
// Each offer told makes a client take back its accord: none is sent that changes nothing.
#pragma once

#include "game/client/packets/Inventory.h"

#include <cm/bytes/Expected.h>

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace cm::client
{

inline constexpr std::uint8_t trade_slots = 7;
inline constexpr std::uint8_t trade_shown_slot = 6; // the last one: it is shown, to be enchanted, and stays its owner's

enum class TradeStatus : std::uint8_t // the same in the three versions
{
    busy = 0, // the client of who asked says so; that of the other says nothing, and forgets who asked
    begin = 1,
    open = 2,
    cancelled = 3, // with complete and closed, the only ones that close a window and give back the use of what was shown
    accepted = 4,
    no_target = 6,
    back_to_trade = 7, // both accords are off
    complete = 8,
    not_accepted = 9, // the other's is
    too_far = 10,
    wrong_faction = 11,
    closed = 12,
    ignores_you = 14,
    you_stunned = 15,
    target_stunned = 16,
    you_dead = 17,
    target_dead = 18,
    you_leaving = 19,
    target_leaving = 20,
};
[[nodiscard]] std::vector<std::uint8_t> write_trade_status(TradeStatus status); // those with nothing more
[[nodiscard]] std::vector<std::uint8_t> write_trade_begin(std::uint64_t other);
[[nodiscard]] std::vector<std::uint8_t> write_trade_open(std::uint32_t trade);
// `its_own`: what refuses is with who is told, else with the other. Bags that are full and too many of an item are said so.
[[nodiscard]] std::vector<std::uint8_t> write_trade_closed(std::uint8_t error, bool its_own);

struct TradeItem
{
    std::uint8_t slot = 0;
    std::uint32_t entry = 0;
    std::uint32_t display = 0;
    std::uint32_t count = 0;
    bool wrapped = false;
    std::uint64_t wrapped_by = 0;
    std::uint32_t enchantment = 0;
    std::array<std::uint32_t, 3> gems{};
    std::uint64_t made_by = 0;
    std::uint32_t charges = 0;
    std::uint32_t suffix = 0;
    std::uint32_t random_property = 0;
    std::uint32_t lock = 0;
    std::uint32_t max_durability = 0;
    std::uint32_t durability = 0;

    friend bool operator==(TradeItem const&, TradeItem const&) = default;
};
struct TradeOffer
{
    bool others = false; // else its own
    std::uint32_t trade = 0;
    std::uint32_t changes = 1; // asked by its client; its own is not listened to when it is told of fewer than it asked
    std::uint32_t version = 1; // it comes back in CMSG_ACCEPT_TRADE
    std::uint32_t money = 0;
    std::uint32_t spell = 0;
    std::vector<TradeItem> items{};

    friend bool operator==(TradeOffer const&, TradeOffer const&) = default;
};
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_trade_offer(TradeOffer const& offer);
[[nodiscard]] cm::expected<TradeOffer, std::string> read_trade_offer(std::span<const std::uint8_t> body); // a test's client

struct TradeItemPlace
{
    std::uint8_t slot = 0; // of the trade; it may be any number
    InventoryPlace from;
};
[[nodiscard]] cm::expected<TradeItemPlace, std::string> read_set_trade_item(std::span<const std::uint8_t> body);
[[nodiscard]] cm::expected<std::uint8_t, std::string> read_clear_trade_item(std::span<const std::uint8_t> body);
[[nodiscard]] cm::expected<std::uint32_t, std::string> read_set_trade_gold(std::span<const std::uint8_t> body);
[[nodiscard]] cm::expected<std::uint32_t, std::string> read_accept_trade(std::span<const std::uint8_t> body);

} // namespace cm::client
