// SPDX-License-Identifier: MIT
// The items. One is one row, in one place: who has it (a character, a mail), what it is in (one of the holder's own slots, or a bag
// of its own), and the slot. To change place or owner is to change that row: it is never deleted to be made again elsewhere, so that
// no fall loses it, nor leaves two of it. Its row goes when the item is destroyed.
//
// The own slots of a character are all of its equipment, backpack, bags, bank and keyring: the game numbers them, nothing here knows
// which is which.
//
// What the map that plays a character may write of its items:
//   - one that it has already: moved, changed, destroyed;
//   - a new one, with a number of this map's reserves (Ids.h);
//   - in a write of several characters only, one that another of them has;
//   - in a bag that it has too, in its own slots; and a bag does not leave with something in it.
// In the writer's transactions, except what reads.
#pragma once

#include "vault/db/Saves.h"

#include <cm/bytes/Expected.h>
#include <cm/link/msg/StoreMap.h>
#include <cm/store/Database.h>
#include <cm/store/Error.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>

namespace cm::vault
{

enum class HolderKind : std::uint8_t // in the database: a number never changes
{
    character = 1,
    mail = 2,
    auction = 3,
    guild_bank = 4,
};

[[nodiscard]] constexpr HolderKind holder_kind(link::msg::OwnerKind kind) noexcept
{
    return static_cast<HolderKind>(static_cast<std::uint8_t>(kind) + 1);
}

struct Holder
{
    HolderKind kind = HolderKind::character;
    std::int64_t id = 0;
    std::int64_t realm = 0;

    [[nodiscard]] bool operator==(Holder const&) const = default;
};

struct ItemPlace
{
    Holder holder;
    std::int64_t container = 0; // 0: one of the holder's own slots; otherwise the number of the bag
    std::int64_t slot = 0;

    [[nodiscard]] bool operator==(ItemPlace const&) const = default;
};

struct Item
{
    ItemPlace place;
    std::int64_t entry = 0;
    std::int64_t count = 0;
};

[[nodiscard]] cm::expected<std::optional<Item>, store::Error> find_item(store::Database& db, std::int64_t item);
[[nodiscard]] cm::expected<bool, store::Error> has_inside(store::Database& db, std::int64_t bag);

// All that a holder has, or one item of it (`only`), with what belongs to each. In the order of their numbers.
[[nodiscard]] cm::expected<link::msg::gen::ItemRows, store::Error> read_items(
    store::Database& db, Holder const& holder, std::optional<std::int64_t> only = {});

// It must exist before it holds anything; it goes only once it holds nothing.
[[nodiscard]] cm::expected<void, store::Error> add_holder(store::Database& db, Holder const& holder);
[[nodiscard]] cm::expected<void, store::Error> remove_holder(store::Database& db, Holder const& holder);

// Destroys all that a holder has, with what was written on it.
[[nodiscard]] cm::expected<void, store::Error> destroy_items(store::Database& db, Holder const& holder);
// A text that no item and no letter names any more goes; another stays.
[[nodiscard]] cm::expected<void, store::Error> remove_unused_text(store::Database& db, std::int64_t text);

// To a free place (otherwise an error of the kind `constraint`).
[[nodiscard]] cm::expected<void, store::Error> move_item(store::Database& db, std::int64_t item, ItemPlace const& to);

// Why nothing of it may be kept: the database's own error, or what one of the writes asks and may not.
struct Fault
{
    std::optional<store::Error> error;
    std::size_t culprit = 0; // its rank
    std::string why;
};

// The items of these writes, which go together; each was checked by itself (msg::check).
[[nodiscard]] cm::expected<void, Fault> write_items(
    store::Database& db, MapOf const& map, std::span<link::msg::WriteEntry const> writes);

// How many of each kind of item these characters have together.
using Units = std::map<std::int64_t, std::int64_t>;
[[nodiscard]] cm::expected<Units, store::Error> units_of(store::Database& db, std::span<link::msg::WriteEntry const> writes);

} // namespace cm::vault
