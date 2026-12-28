// SPDX-License-Identifier: MIT
#include "game/client/packets/Inventory.h"

#include "game/client/Version.h"

#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>

#include <utility>

namespace cm::client
{

namespace
{

constexpr std::uint8_t error_level = 1;
constexpr std::uint8_t error_bind_confirm = 81;
constexpr std::uint8_t error_limit_carried = 84;
constexpr std::uint8_t error_limit_socketed = 85;
constexpr std::uint8_t error_purchase_level = 87;
constexpr std::uint8_t error_limit_equipped = 89;

InventoryPlace place_of(bytes::Reader& r)
{
    InventoryPlace place;
    place.bag = r.u8();
    place.slot = r.u8();
    return place;
}

template <class T>
cm::expected<T, std::string> whole(bytes::Reader const& r, T value, char const* name)
{
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{name} + ": not its size");
    return value;
}

} // namespace

cm::expected<ItemMove, std::string> read_swap_item(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    ItemMove move;
    move.to = place_of(r);
    move.from = place_of(r);
    return whole(r, move, "CMSG_SWAP_ITEM");
}

cm::expected<ItemMove, std::string> read_swap_inv_item(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    ItemMove move;
    move.from.slot = r.u8();
    move.to.slot = r.u8();
    if (since(Expansion::wotlk))
        std::swap(move.from, move.to);
    return whole(r, move, "CMSG_SWAP_INV_ITEM");
}

cm::expected<InventoryPlace, std::string> read_item_place(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const place = place_of(r);
    return whole(r, place, "an item's place");
}

cm::expected<ItemToSlot, std::string> read_autoequip_item_slot(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    ItemToSlot out;
    out.item = r.u64();
    out.slot = r.u8();
    return whole(r, out, "CMSG_AUTOEQUIP_ITEM_SLOT");
}

cm::expected<ItemMove, std::string> read_autostore_bag_item(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    ItemMove move;
    move.from = place_of(r);
    move.to.bag = r.u8();
    return whole(r, move, "CMSG_AUTOSTORE_BAG_ITEM");
}

cm::expected<ItemCount, std::string> read_split_item(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    ItemCount out;
    out.move.from = place_of(r);
    out.move.to = place_of(r);
    out.count = since(Expansion::wotlk) ? r.u32() : r.u8();
    return whole(r, out, "CMSG_SPLIT_ITEM");
}

cm::expected<ItemCount, std::string> read_destroy_item(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    ItemCount out;
    out.move.from = place_of(r);
    if (since(Expansion::wotlk))
        out.count = r.u32();
    else
    {
        out.count = r.u8();
        static_cast<void>(r.bytes(3));
    }
    return whole(r, out, "CMSG_DESTROYITEM");
}

cm::expected<std::uint32_t, std::string> read_set_ammo(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const item = r.u32();
    return whole(r, item, "CMSG_SET_AMMO");
}

cm::expected<std::vector<std::uint8_t>, std::string> write_inventory_change_failure(InventoryFailure const& failure)
{
    if (failure.error == 0)
        return std::vector<std::uint8_t>{0};
    bool const tbc = since(Expansion::tbc);
    bool const wotlk = since(Expansion::wotlk);
    bool const level = failure.error == error_level || (wotlk && failure.error == error_purchase_level);
    bool const category = wotlk && (failure.error == error_limit_carried || failure.error == error_limit_socketed ||
                                    failure.error == error_limit_equipped);
    if (category && failure.detail == 0)
        return cm::unexpected("SMSG_INVENTORY_CHANGE_FAILURE: error " + std::to_string(failure.error) +
                              " without its category");
    bytes::Writer w{38};
    w.u8(failure.error);
    if (level && !tbc)
        w.u32(failure.detail);
    w.u64(failure.item);
    w.u64(failure.other);
    w.u8(failure.bag);
    if ((level && tbc) || category)
        w.u32(failure.detail);
    else if (tbc && failure.error == error_bind_confirm)
    {
        w.u64(failure.from_bag);
        w.u32(failure.detail);
        w.u64(failure.to_bag);
    }
    return std::move(w).take();
}

std::optional<std::uint8_t> quiet_inventory_error() noexcept
{
    if (before(Expansion::tbc))
        return std::nullopt;
    return since(Expansion::wotlk) ? std::uint8_t{83} : std::uint8_t{82};
}

std::vector<std::uint8_t> write_destroy_object(std::uint64_t guid)
{
    bytes::Writer w{9};
    w.u64(guid);
    if (since(Expansion::wotlk))
        w.u8(0);
    return std::move(w).take();
}

} // namespace cm::client
