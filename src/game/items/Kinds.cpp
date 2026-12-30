// SPDX-License-Identifier: MIT
#include "game/items/Kinds.h"

#include <algorithm>
#include <limits>

namespace cm::items
{

namespace
{

constexpr std::uint32_t while_worn = 1; // the trigger of a spell

std::uint8_t byte(std::uint32_t value) noexcept
{
    return static_cast<std::uint8_t>(std::min<std::uint32_t>(value, 0xFF));
}

} // namespace

ItemKind item_kind(std::uint32_t entry, client::ItemNumbers const& n) noexcept
{
    ItemKind kind;
    kind.entry = entry;
    kind.item_class = byte(n.item_class);
    kind.item_subclass = byte(n.item_subclass);
    kind.inventory_type = byte(n.inventory_type);
    kind.bonding = byte(n.bonding);
    kind.container_slots = static_cast<std::uint8_t>(std::min<std::uint32_t>(n.container_slots, 36));
    kind.flags = n.flags;
    kind.bag_family = n.bag_family;
    kind.class_mask = n.class_mask;
    kind.race_mask = n.race_mask;
    kind.required_level = n.required_level;
    kind.required_skill = n.required_skill;
    kind.required_skill_rank = n.required_skill_rank;
    kind.required_spell = n.required_spell;
    kind.required_honor_rank = n.required_honor_rank;
    kind.required_faction = n.required_reputation_faction;
    kind.required_faction_rank = n.required_reputation_rank;
    kind.most = n.max_count > 0 ? static_cast<std::uint32_t>(n.max_count) : 0;
    // A stack is an int in the store; "no limit" is the greatest. A bag never stacks, whatever its row says.
    kind.stack = kind.bag() ? 1U
                 : n.stackable < 0
                     ? static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max())
                     : static_cast<std::uint32_t>(std::max(n.stackable, 1));
    kind.max_durability = n.max_durability;
    kind.duration_s = n.duration_s;
    kind.team = static_cast<std::uint8_t>(n.flags_2 & 3);
    return kind;
}

stats::Item stats_item(client::ItemNumbers const& n) noexcept
{
    stats::Item out;
    out.item_class = byte(n.item_class);
    out.item_subclass = byte(n.item_subclass);
    out.armor = static_cast<std::uint32_t>(std::max(n.armor, 0));
    out.resistances = n.resistances;
    out.block = n.block;
    out.delay_ms = n.delay_ms;
    out.item_set = n.item_set;
    for (std::size_t i = 0; i < out.bonuses.size(); ++i)
        if (n.stats[i].type >= 0 && n.stats[i].type <= 0xFF)
            out.bonuses[i] = {static_cast<std::uint8_t>(n.stats[i].type), n.stats[i].value};
    for (std::size_t i = 0; i < out.damages.size(); ++i)
        out.damages[i] = {n.damages[i].min, n.damages[i].max, byte(n.damages[i].school)};
    for (std::size_t i = 0; i < out.spells.size(); ++i)
        if (n.spells[i].trigger == while_worn)
            out.spells[i] = n.spells[i].spell;
    out.scaling = n.scaling_stat_distribution;
    out.scaling_mask = n.scaling_stat_value;
    return out;
}

} // namespace cm::items
