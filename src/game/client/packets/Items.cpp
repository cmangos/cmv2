// SPDX-License-Identifier: MIT
#include "game/client/packets/Items.h"

#include "game/client/Version.h"
#include "game/client/packets/Texts.h"

#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>

#include <algorithm>
#include <bit>
#include <limits>

namespace cm::client
{

namespace
{

constexpr std::uint32_t no_item = 0x80000000;
constexpr std::size_t max_item_description = 1023;
constexpr std::uint32_t class_consumable = 0;
constexpr std::uint32_t class_trade_goods = 7;
constexpr std::uint32_t last_trade_goods_1_12 = 3; // its last subclass in the ItemSubClass.dbc of 1.12.1

std::uint32_t subclass(ItemNumbers const& n)
{
    if (before(Expansion::tbc) && (n.item_class == class_consumable ||
                                   (n.item_class == class_trade_goods && n.item_subclass > last_trade_goods_1_12)))
        return 0;
    return n.item_subclass;
}

// "No limit".
std::int32_t limit(std::int32_t value)
{
    return value < 0 && since(Expansion::wotlk) ? std::numeric_limits<std::int32_t>::max() : value;
}

std::uint32_t bag_family(std::uint32_t mask)
{
    if (since(Expansion::tbc) || mask == 0)
        return mask;
    return static_cast<std::uint32_t>(std::countr_zero(mask)) + 1;
}

} // namespace

cm::expected<std::uint32_t, std::string> read_item_query(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const entry = r.u32();
    if (before(Expansion::tbc))
        r.skip(8); // a GUID
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"CMSG_ITEM_QUERY_SINGLE: not one item"});
    return entry;
}

cm::expected<std::uint32_t, std::string> read_item_name_query(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    auto const entry = r.u32();
    r.skip(8); // a GUID
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"CMSG_ITEM_NAME_QUERY: not one item and a GUID"});
    return entry;
}

std::vector<std::uint8_t> write_item_card(ItemCard const& card)
{
    bool const tbc = since(Expansion::tbc);
    bool const wotlk = since(Expansion::wotlk);
    auto const& n = card.numbers;
    auto const name = fit(first_string(card.name), max_item_name());
    auto const description = fit(first_string(card.description), max_item_description);
    bytes::Writer w{640 + name.size() * (tbc ? 1 : 4) + description.size()};
    w.u32(card.entry);
    w.u32(n.item_class);
    w.u32(subclass(n));
    if (tbc)
        w.i32(n.sound_override_subclass);
    w.cstring(name);
    for (int i = 0; i < 3; ++i)
        w.cstring(tbc ? std::string_view{} : name);
    w.u32(n.display_id);
    w.u32(n.quality);
    w.u32(n.flags);
    if (wotlk)
        w.u32(n.flags_2);
    w.u32(n.buy_price);
    w.u32(n.sell_price);
    w.u32(n.inventory_type);
    w.i32(n.class_mask);
    w.i32(n.race_mask);
    w.u32(n.item_level);
    w.u32(n.required_level);
    w.u32(n.required_skill);
    w.u32(n.required_skill_rank);
    w.u32(n.required_spell);
    w.u32(n.required_honor_rank);
    w.u32(n.required_city_rank);
    w.u32(n.required_reputation_faction);
    w.u32(n.required_reputation_rank);
    w.i32(limit(n.max_count));
    w.i32(limit(n.stackable));
    w.u32(n.container_slots);
    std::span<ItemNumbers::Stat const> stats{n.stats};
    if (wotlk)
    {
        stats = stats.first(std::min<std::size_t>(n.stats_count, stats.size()));
        w.u32(static_cast<std::uint32_t>(stats.size()));
    }
    for (auto const& stat : stats)
    {
        w.i32(wotlk ? std::max(stat.type, 0) : stat.type); // among those counted, a type at least
        w.i32(stat.value);
    }
    if (wotlk)
    {
        w.u32(n.scaling_stat_distribution);
        w.u32(n.scaling_stat_value);
    }
    for (auto const& damage : std::span{n.damages}.first(wotlk ? 2 : 5))
    {
        w.f32(damage.min);
        w.f32(damage.max);
        w.u32(damage.school);
    }
    w.i32(n.armor);
    for (auto const resistance : n.resistances)
        w.i32(resistance);
    w.u32(n.delay_ms);
    w.u32(n.ammo_type);
    w.f32(n.ranged_mod_range);
    for (auto const& spell : n.spells)
    {
        w.u32(spell.spell);
        w.u32(spell.trigger);
        w.i32(spell.charges);
        w.i32(spell.cooldown_ms);
        w.u32(spell.category);
        w.i32(spell.category_cooldown_ms);
    }
    w.u32(n.bonding);
    w.cstring(description);
    w.u32(n.page_text);
    w.u32(n.language);
    w.u32(n.page_material);
    w.u32(n.start_quest);
    w.u32(n.lock);
    w.i32(n.material);
    w.u32(n.sheath);
    w.u32(n.random_property);
    if (tbc)
        w.u32(n.random_suffix);
    w.u32(n.block);
    w.u32(n.item_set);
    w.u32(n.max_durability);
    w.u32(n.area);
    w.u32(n.map);
    w.u32(bag_family(n.bag_family));
    if (tbc)
    {
        w.u32(n.totem_category);
        for (auto const colour : n.sockets)
        {
            w.u32(colour);
            w.u32(0); // its content: none, of an item in general
        }
        w.u32(n.socket_bonus);
        w.u32(n.gem_properties);
        w.i32(n.required_disenchant_skill);
        w.f32(n.armor_damage_modifier);
        w.u32(n.duration_s);
    }
    if (wotlk)
    {
        w.u32(n.limit_category);
        w.u32(n.holiday);
    }
    return std::move(w).take();
}

std::vector<std::uint8_t> write_no_item(std::uint32_t entry)
{
    bytes::Writer w{4};
    w.u32(entry | no_item);
    return std::move(w).take();
}

std::vector<std::uint8_t> write_item_name(std::uint32_t entry, std::string_view name, std::uint32_t inventory_type)
{
    name = fit(first_string(name), max_item_name());
    bytes::Writer w{9 + name.size()};
    w.u32(entry);
    w.cstring(name);
    if (since(Expansion::tbc))
        w.u32(inventory_type);
    return std::move(w).take();
}

} // namespace cm::client
