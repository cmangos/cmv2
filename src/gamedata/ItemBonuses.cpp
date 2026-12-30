// SPDX-License-Identifier: MIT
#include "gamedata/ItemBonuses.h"

#include <algorithm>
#include <utility>

namespace cm::gamedata
{

namespace
{

constexpr std::uint8_t uncommon = 2;
constexpr std::uint8_t rare = 3;
constexpr std::uint8_t epic = 4;

// The place of an item among the points of a random suffix, by where it is worn. (The items of official characters of 2.4.1
// agree: neck, shoulders, feet and hands.)
constexpr std::uint8_t no_points = 0xFF;
constexpr std::array<std::uint8_t, 29> suffix_places{
    no_points, // not worn
    0,         // head
    2,         // neck
    1,         // shoulders
    0,         // body
    0,         // chest
    1,         // waist
    0,         // legs
    1,         // feet
    2,         // wrists
    1,         // hands
    2,         // finger
    1,         // trinket
    3,         // one-hand weapon
    2,         // shield
    4,         // ranged
    2,         // back
    0,         // two-hand weapon
    no_points, // bag
    no_points, // tabard
    0,         // robe
    3,         // main hand
    3,         // off hand
    2,         // held in the off hand
    no_points, // ammunition
    4,         // thrown
    4,         // ranged, right
    no_points, // quiver
    no_points, // relic
};

} // namespace

cm::expected<ItemBonuses, std::string> ItemBonuses::read(ClientData& client)
{
    ItemBonuses out;
    out.version = client.version();
    std::string error;
    auto const into = [&]<class Row>(Table<Row>& table) {
        if (!error.empty())
            return;
        if (auto read = client.read<Row>())
            table = std::move(*read);
        else
            error = read.error();
    };
    into(out.enchantments);
    into(out.properties);
    into(out.sets);
    if (out.version >= link::Expansion::tbc)
    {
        into(out.suffixes);
        into(out.points);
        into(out.gems);
        into(out.gem_conditions);
    }
    if (out.version >= link::Expansion::wotlk)
    {
        into(out.scaling_bonuses);
        into(out.scaling_points);
    }
    if (!error.empty())
        return cm::unexpected(std::move(error));
    return out;
}

std::uint32_t ItemBonuses::suffix_points(std::uint32_t item_level, std::uint8_t quality, std::uint8_t inventory_type) const noexcept
{
    auto const place = inventory_type < suffix_places.size() ? suffix_places[inventory_type] : no_points;
    auto const* const at = place == no_points ? nullptr : points.find(item_level);
    if (at == nullptr)
        return 0;
    switch (quality)
    {
    case uncommon: return at->uncommon[place];
    case rare: return at->rare[place];
    case epic: return at->epic[place];
    default: return 0;
    }
}

std::uint32_t ItemBonuses::gem_colors(std::uint32_t enchantment) const noexcept
{
    auto const rows = gems.rows();
    auto const gem = std::ranges::find(rows, enchantment, &GemProperties::enchantment);
    return enchantment == 0 || gem == rows.end() ? 0 : gem->colors;
}

std::size_t ItemBonuses::memory() const noexcept
{
    return enchantments.memory() + properties.memory() + suffixes.memory() + points.memory() + sets.memory() + gems.memory() +
           gem_conditions.memory() + scaling_bonuses.memory() + scaling_points.memory();
}

} // namespace cm::gamedata
