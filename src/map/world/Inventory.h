// SPDX-License-Identifier: MIT
// The items of a player as its client knows them: each with its own fields, which no one else is told of; and what is seen of those it wears,
// on itself, which all see. Made from its rows. Nothing is decided here: they change by one door alone, Items.h.
#pragma once

#include "map/world/MapCopy.h"

#include <cm/link/msg/gen/CharacterRows.h>

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace cm::map::world
{

struct OwnItem
{
    std::uint64_t id = 0;   // its number at the store
    std::uint64_t guid = 0; // for the clients: of this world, never the same as another's, and not its number
    std::uint8_t bag = 0;   // the slot of the bag it is in; 0: its owner's own slots
    std::uint8_t slot = 0;
    bool container = false;
    bool born = false; // its client was not told of it yet
    Fields fields;
};

struct Inventory
{
    std::vector<OwnItem> items;
    std::vector<std::uint64_t> gone; // GUIDs, to be told before the rest
    bool changed = false;            // some are to be told, or born
    bool entered = false;            // its client has them
};

// What an item is besides its row, by its kind. None: nobody knows what it is.
struct ItemFacts
{
    std::uint32_t max_durability = 0;
    std::uint32_t container_slots = 0; // of a bag
    std::array<std::int32_t, 5> charges{};
};

inline constexpr std::uint8_t visible_slots = 19; // what is worn, and seen

// Where the fields of a player name the item of one of its own slots. None: its version has no such slot.
struct SlotField
{
    client::Field name{};
    std::uint16_t offset = 0;
};
[[nodiscard]] std::optional<SlotField> slot_field(std::uint8_t slot) noexcept;

// An item from its row and what hangs on it: its number, its slot, its fields. `guid`: its own.
[[nodiscard]] OwnItem own_item(link::msg::gen::CharacterRows const& rows, link::msg::gen::ItemRow const& row, std::optional<ItemFacts> const& facts,
    std::uint64_t guid, std::uint64_t owner, std::uint64_t contained);
// What is seen of the item worn in `slot`; null: nothing is.
void show_worn(MapCopy& m, entt::entity who, std::uint8_t slot, OwnItem const* item);

// --- For Sight.cpp ---

[[nodiscard]] std::uint32_t item_count(MapCopy const& m, entt::entity who);
// A block that creates each: what it wears, each bag followed by what is in it, its backpack, its bank, its keys.
template <link::Expansion E>
void write_items(MapCopy const& m, entt::entity who, Bytes& body);
// Its client is told what changed of itself and of its items, in one update: those it had, itself, those that are born. Before it, those gone.
void tell_own(MapCopy& m, entt::entity who);
void items_told(MapCopy& m, entt::entity who);

} // namespace cm::map::world
