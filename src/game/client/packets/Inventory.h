// SPDX-License-Identifier: MIT
// The packets a player moves its items with, and the two answers that are not fields. A bag is named by the slot that
// holds it (19 to 22; the bank's), the character's own slots by 255; any bag 0, any slot 255 (InventoryPlace).
//
//   CMSG_SWAP_ITEM            u8 to bag, u8 to slot, u8 from bag, u8 from slot
//   CMSG_SWAP_INV_ITEM        both in its own slots: u8 from, u8 to; 3.3.5a: u8 to, u8 from (a helm taken off is
//                             "25 00")
//   CMSG_AUTOEQUIP_ITEM       u8 bag, u8 slot; so CMSG_AUTOBANK_ITEM and CMSG_AUTOSTORE_BANK_ITEM
//   CMSG_AUTOEQUIP_ITEM_SLOT  u64 item, u8 to slot
//   CMSG_AUTOSTORE_BAG_ITEM   u8 bag, u8 slot, u8 to bag
//   CMSG_SPLIT_ITEM           u8 from bag, u8 from slot, u8 to bag, u8 to slot, u8 count (3.3.5a: u32)
//   CMSG_DESTROYITEM          u8 bag, u8 slot, u8 count, 3 bytes not read (3.3.5a: u32 count); a count of 0: all of it
//   CMSG_SET_AMMO             u32 item, 0: none
//   SMSG_INVENTORY_CHANGE_FAILURE  u8 error (0: alone); u64 item, u64 item, u8 bag; then what the error adds:
//                               1            u32 the level asked (1.12.1: before the items)
//                               81           since 2.4.3: u64 the bag it comes from, u32 its slot there, u64 the bag it goes
//                                            to: the client asks whether to bind it
//                               84, 85, 89   3.3.5a: u32 a category of ItemLimitCategory.dbc: its client closes for another
//                               87           3.3.5a: u32 the level asked
//                             The client puts both items back as they were: without it, they stay grey. All is always
//                             told: what lacks is what its memory held, and it frees items at random.
//   SMSG_DESTROY_OBJECT       u64 GUID; 3.x: u8 whether it dies
//
// A move that changes nothing: quiet_inventory_error, which frees the items without a word. 1.12.1 has none among these.
#pragma once

#include <cm/bytes/Expected.h>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace cm::client
{

struct InventoryPlace
{
    static constexpr std::uint8_t own = 255;    // a bag: the character's own slots
    static constexpr std::uint8_t anywhere = 0; // a bag: any
    static constexpr std::uint8_t any = 255;    // a slot: any

    std::uint8_t bag = own;
    std::uint8_t slot = any;

    friend bool operator==(InventoryPlace const&, InventoryPlace const&) = default;
};

struct ItemMove
{
    InventoryPlace from;
    InventoryPlace to;

    friend bool operator==(ItemMove const&, ItemMove const&) = default;
};
struct ItemToSlot
{
    std::uint64_t item = 0;
    std::uint8_t slot = 0;
};
struct ItemCount // of a split or a destruction
{
    ItemMove move; // a destruction: from
    std::uint32_t count = 0;
};

[[nodiscard]] cm::expected<ItemMove, std::string> read_swap_item(std::span<const std::uint8_t> body);
[[nodiscard]] cm::expected<ItemMove, std::string> read_swap_inv_item(std::span<const std::uint8_t> body);
[[nodiscard]] cm::expected<InventoryPlace, std::string> read_item_place(std::span<const std::uint8_t> body);
[[nodiscard]] cm::expected<ItemToSlot, std::string> read_autoequip_item_slot(std::span<const std::uint8_t> body);
[[nodiscard]] cm::expected<ItemMove, std::string> read_autostore_bag_item(std::span<const std::uint8_t> body);
[[nodiscard]] cm::expected<ItemCount, std::string> read_split_item(std::span<const std::uint8_t> body);
[[nodiscard]] cm::expected<ItemCount, std::string> read_destroy_item(std::span<const std::uint8_t> body);
[[nodiscard]] cm::expected<std::uint32_t, std::string> read_set_ammo(std::span<const std::uint8_t> body);

struct InventoryFailure
{
    std::uint8_t error = 0; // the client's; past 58, the versions number them otherwise
    std::uint64_t item = 0;
    std::uint64_t other = 0;
    std::uint8_t bag = 0;     // the bag whose kind refuses (error 16)
    std::uint32_t detail = 0; // the level asked (1, 87), the category (84, 85, 89), the slot it comes from (81)
    std::uint64_t from_bag = 0; // 81
    std::uint64_t to_bag = 0;   // 81
};
// Fails without a category for an error of 3.3.5a that asks one: its client would close.
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_inventory_change_failure(
    InventoryFailure const& failure);
// The error that says nothing; none in 1.12.1.
[[nodiscard]] std::optional<std::uint8_t> quiet_inventory_error() noexcept;
[[nodiscard]] std::vector<std::uint8_t> write_destroy_object(std::uint64_t guid);

} // namespace cm::client
