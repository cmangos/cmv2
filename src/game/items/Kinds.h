// SPDX-License-Identifier: MIT
// What is read of the card of an item (client::ItemNumbers), once for its kind: by the rules of what is carried, by the characteristics.
#pragma once

#include "game/client/packets/Items.h"
#include "game/stats/Sources.h"

#include <cstdint>

namespace cm::items
{

// The client's inventory types (InventoryType), the same in the three versions.
enum class Type : std::uint8_t
{
    none = 0,
    head = 1,
    neck,
    shoulders,
    body,
    chest,
    waist,
    legs,
    feet,
    wrists,
    hands,
    finger,
    trinket,
    weapon,
    shield,
    ranged,
    cloak,
    two_hand,
    bag,
    tabard,
    robe,
    main_hand,
    off_hand,
    held,
    ammo,
    thrown,
    ranged_right,
    quiver,
    relic,
};

namespace item_class
{
inline constexpr std::uint8_t consumable = 0;
inline constexpr std::uint8_t container = 1;
inline constexpr std::uint8_t weapon = 2;
inline constexpr std::uint8_t armor = 4;
inline constexpr std::uint8_t projectile = 6;
inline constexpr std::uint8_t quiver = 11;
} // namespace item_class

// What the rules read of an item's card.
struct ItemKind
{
    std::uint32_t entry = 0;
    std::uint8_t item_class = 0;
    std::uint8_t item_subclass = 0;
    std::uint8_t inventory_type = 0;
    std::uint8_t bonding = 0;
    std::uint8_t container_slots = 0;
    std::uint32_t flags = 0;
    std::uint32_t bag_family = 0;
    std::int32_t class_mask = -1;
    std::int32_t race_mask = -1;
    std::uint32_t required_level = 0;
    std::uint32_t required_skill = 0;
    std::uint32_t required_skill_rank = 0;
    std::uint32_t required_spell = 0;
    std::uint32_t required_honor_rank = 0;
    std::uint32_t required_faction = 0;
    std::uint32_t required_faction_rank = 0;
    std::uint32_t most = 0;  // the character may have; 0: any number
    std::uint32_t stack = 1; // in one place
    std::uint32_t max_durability = 0;
    std::uint32_t duration_s = 0;
    std::uint8_t team = 0; // 3.3.5a: 1 the Horde's alone, 2 the Alliance's

    [[nodiscard]] bool bag() const noexcept { return container_slots > 0; }
};

[[nodiscard]] constexpr Type type_of(ItemKind const& kind) noexcept
{
    return static_cast<Type>(kind.inventory_type);
}

[[nodiscard]] ItemKind item_kind(std::uint32_t entry, client::ItemNumbers const& numbers) noexcept;
// What it gives to who wears it: the spells are those of its use while worn.
[[nodiscard]] stats::Item stats_item(client::ItemNumbers const& numbers) noexcept;

} // namespace cm::items
