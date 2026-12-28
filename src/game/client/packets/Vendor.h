// SPDX-License-Identifier: MIT
// Buying, selling, the repairs, the bank. The requests to open a
// vendor's list and a bank are a creature's GUID (Gossip.h).
//
//   SMSG_LIST_INVENTORY    u64 npc, u8 articles, each: u32 number, u32 item, u32 display, u32 stock (0xFFFFFFFF: any),
//                          u32 price of a lot, u32 durability (0xFFFFFFFF: it has none), u32 how many a lot is, since
//                          2.x u32 extended cost. The numbers begin at 1 and stay the same: one buys by them
//   CMSG_BUY_ITEM          u64 npc, u32 item, u8 lots, u8 1; 3.3.5a: u64 npc, u32 item, u32 number, u32 lots, u8 1
//   CMSG_BUY_ITEM_IN_SLOT  u64 npc, u32 item, u64 bag (its player: its own slots), u8 slot, u8 lots; 3.3.5a: the number
//                          after the item, u32 lots
//   SMSG_BUY_ITEM          u64 npc, u32 number, u32 stock left (0xFFFFFFFF: any), u32 how many
//   SMSG_BUY_FAILED        u64 npc, u32 number, u8 why (BuyFailure)
//   SMSG_ITEM_PUSH_RESULT  u64 player, u32 from a creature, u32 made, u32 shown, u8 bag, u32 slot (0xFFFFFFFF: on a stack
//                          it had), u32 item, u32 suffix, u32 random property, u32 how many, since 2.x
//                          u32 in all
//   CMSG_SELL_ITEM         u64 npc, u64 item, u8 count (3.3.5a: u32), 0: all of it
//   SMSG_SELL_ITEM         u64 npc, u64 item, u8 why not (SellResult), 0 sold. 3.3.5a says why only of a
//                          vendor it knows: its true GUID
//   CMSG_BUYBACK_ITEM      u64 npc, u32 slot (69 to 80 in 1.12.1, 74 to 85 then)
//   CMSG_REPAIR_ITEM       u64 npc, u64 item (0: all), since 2.x u8 from the guild's bank
//   SMSG_SHOW_BANK         u64 npc
//   CMSG_BUY_BANK_SLOT     u64 npc; SMSG_BUY_BANK_SLOT_RESULT  u32 why not
#pragma once

#include "game/client/packets/Inventory.h"

#include <cm/bytes/Expected.h>

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace cm::client
{

// The most articles its client takes: 128 in 1.12.1, which writes the others over the spells it knows; 150 then (3.3.5a's
// closes past them).
[[nodiscard]] std::size_t max_vendor_rows() noexcept;
inline constexpr std::uint32_t no_limit = 0xFFFF'FFFF;

struct VendorRow
{
    std::uint32_t number = 0;
    std::uint32_t item = 0;
    std::uint32_t display = 0;
    std::uint32_t stock = no_limit;
    std::uint32_t price = 0;
    std::uint32_t durability = 0; // 0: it has none
    std::uint32_t lot = 1;
    std::uint32_t extended_cost = 0;

    friend bool operator==(VendorRow const&, VendorRow const&) = default;
};
// The first max_vendor_rows() of them.
[[nodiscard]] std::vector<std::uint8_t> write_vendor_list(std::uint64_t npc, std::span<const VendorRow> rows);
[[nodiscard]] cm::expected<std::vector<VendorRow>, std::string> read_vendor_list(
    std::span<const std::uint8_t> body); // the tests

struct Purchase
{
    std::uint64_t npc = 0;
    std::uint32_t item = 0;
    std::uint32_t number = 0; // 0 before 3.x: not said
    std::uint32_t lots = 0;
    std::uint64_t bag = 0; // 0: anywhere
    std::uint8_t slot = InventoryPlace::any;
};
[[nodiscard]] cm::expected<Purchase, std::string> read_buy(std::span<const std::uint8_t> body);
[[nodiscard]] cm::expected<Purchase, std::string> read_buy_in_slot(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_buy(Purchase const& purchase); // a test's client

[[nodiscard]] std::vector<std::uint8_t> write_bought(std::uint64_t npc, std::uint32_t number, std::uint32_t stock,
                                                     std::uint32_t count);
enum class BuyFailure : std::uint8_t
{
    not_sold = 0,
    sold_out = 1,
    no_money = 2,
    too_far = 5,
    honor_rank = 11, // 1.12.1
    reputation = 12,
};
[[nodiscard]] std::vector<std::uint8_t> write_buy_failed(std::uint64_t npc, std::uint32_t number, BuyFailure why);

struct ItemPush
{
    std::uint64_t player = 0;
    bool from_npc = false; // else looted, or given
    bool made = false;
    InventoryPlace place;
    bool stacked = false; // on a stack it had: no slot is told
    std::uint32_t item = 0;
    std::uint32_t suffix = 0;
    std::int32_t random_property = 0;
    std::uint32_t count = 0;
    std::uint32_t total = 0;
};
[[nodiscard]] std::vector<std::uint8_t> write_item_push(ItemPush const& push);

struct Sale
{
    std::uint64_t npc = 0;
    std::uint64_t item = 0;
    std::uint32_t count = 0;
};
[[nodiscard]] cm::expected<Sale, std::string> read_sell(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_sell(Sale const& sale); // a test's client
enum class SellResult : std::uint8_t
{
    sold = 0,
    not_found = 1,
    not_wanted = 2,
    no_vendor = 3,
    full_bag = 6,
};
[[nodiscard]] std::vector<std::uint8_t> write_sold(std::uint64_t npc, std::uint64_t item, SellResult result);

struct Buyback
{
    std::uint64_t npc = 0;
    std::uint32_t slot = 0;
};
[[nodiscard]] cm::expected<Buyback, std::string> read_buyback(std::span<const std::uint8_t> body);

struct Repair
{
    std::uint64_t npc = 0;
    std::uint64_t item = 0;
    bool from_guild = false;
};
[[nodiscard]] cm::expected<Repair, std::string> read_repair(std::span<const std::uint8_t> body);

// Why no place for a bag was bought in the bank: 0, no more to buy.
[[nodiscard]] std::vector<std::uint8_t> write_bank_slot_result(std::uint32_t why);

} // namespace cm::client
