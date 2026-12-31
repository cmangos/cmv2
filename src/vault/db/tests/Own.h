// SPDX-License-Identifier: MIT
// Rows of a character for the tests: those that its map writes (OwnRows.h), beside its place, its progress and its items.
#pragma once

#include "vault/db/OwnRows.h"

#include <cm/link/Expansion.h>
#include <cm/link/msg/RowOps.h>
#include <cm/link/msg/gen/CharacterRows.h>

#include <cstdint>

namespace cm::vault::test
{

namespace msg = link::msg;
namespace gen = link::msg::gen;

// The rows of the tables that this store has, and nothing of the others, nor the items.
inline gen::CharacterRows only_own(gen::CharacterRows const& all)
{
    gen::CharacterRows out;
#define CM_VAULT_TEST_TAKE(table) out.table = all.table;
    CM_VAULT_OWN_ROWS(CM_VAULT_TEST_TAKE)
#undef CM_VAULT_TEST_TAKE
    return out;
}

// All of them but the place and the progress, as `n` says and nothing else: two numbers that follow each other differ in every table, by
// a value, a row more or a row less. For a `version` too: it has none of what this one does not have.
inline void grow(gen::CharacterRows& rows, std::uint32_t character, std::int64_t n, link::Expansion version)
{
    auto const small = [n](std::int64_t most) { return static_cast<std::int16_t>(n % most); };
    auto const number = static_cast<std::int32_t>(n);
    bool const last = version == link::Expansion::wotlk;
    bool const titles = version != link::Expansion::classic;
    std::int16_t const specs = last ? 2 : 1;

    auto& sheet = rows.character_sheet.emplace();
    sheet.mana = n % 3 == 0 ? std::nullopt : std::optional{number};
    sheet.rage = number + 1;
    sheet.energy = number % 100;
    if (n % 2 == 0)
    {
        sheet.home_map_id = 1;
        sheet.home_zone_id = number;
        sheet.home_x = static_cast<double>(n) + 0.1;
        sheet.home_y = -static_cast<double>(n) / 3;
        sheet.home_z = 1e-9;
        sheet.talent_reset_at = 1'700'000'000 + n;
    }
    sheet.rest_bonus = static_cast<double>(n) / 7;
    sheet.is_resting = n % 2 == 0;
    sheet.watched_faction = n % 4 == 0 ? std::nullopt : std::optional{number};
    sheet.ammo_entry = n % 5 == 0 ? std::nullopt : std::optional{number};
    sheet.bank_bag_slots = small(8);
    sheet.action_bars_shown = static_cast<std::uint8_t>(n % 256);
    sheet.helm_hidden = n % 2 == 1;
    sheet.cloak_hidden = n % 3 == 1;
    sheet.talent_reset_cost = number * 100;
    sheet.outfit_given = true;
    sheet.spells_given = n % 2 == 1;
    if (titles)
    {
        sheet.chosen_title = number;
        sheet.dungeon_difficulty = small(2);
    }
    if (last)
    {
        sheet.runic_power = number;
        sheet.spec_count = 2;
        sheet.active_spec = small(2);
        sheet.raid_difficulty = small(4);
    }

    auto& bits = rows.character_bits.emplace();
    bits.explored_areas.assign(static_cast<std::size_t>(n % 5), 0xFF);
    bits.explored_areas.push_back(static_cast<std::uint8_t>(n % 255 + 1));
    if (titles && n % 2 == 0)
        bits.known_titles = {0, static_cast<std::uint8_t>(n % 255 + 1)};

    rows.character_outfit.clear();
    rows.character_spell.clear();
    rows.character_talent.clear();
    rows.character_glyph.clear();
    rows.character_spell_cooldown.clear();
    rows.character_aura.clear();
    rows.character_aura_effect.clear();
    rows.character_skill.clear();
    rows.character_skill_forgotten.clear();
    rows.character_reputation.clear();
    rows.character_action.clear();
    rows.character_taxi_node.clear();
    rows.character_taxi_path.clear();
    rows.character_equipment_set.clear();
    rows.character_equipment_set_item.clear();
    for (std::int16_t i = 0; i < 2 + small(4); ++i)
    {
        rows.character_outfit.push_back({.equip_slot = i, .display_id = number, .inventory_type = i, .enchant_visual = i});
        rows.character_spell.push_back({.spell_id = 100 + number % 3 + i, .active = i % 2 == 0, .disabled = n % 2 == 0});
        rows.character_skill.push_back({.skill_id = 40 + i, .skill_value = number, .skill_max = 5 * i});
        rows.character_reputation.push_back({.faction_id = 60 + i, .standing = -number, .flags = i});
        rows.character_taxi_node.push_back({.node_id = number % 7 + i});
        if (n % 2 == 0)
            rows.character_taxi_path.push_back({.step = i, .node_id = number + i});
        for (std::int16_t spec = 0; spec < specs; ++spec)
        {
            rows.character_talent.push_back({.spec = spec, .talent_id = 7 * i, .talent_rank = small(5)});
            rows.character_action.push_back({.spec = spec, .button = i, .action_id = number, .action_type = 0});
            if (last)
                rows.character_glyph.push_back({.spec = spec, .glyph_slot = i, .glyph_id = number});
        }
        rows.character_spell_cooldown.push_back({.spell_id = i, .item_entry = i, .category_id = 3, .remaining_ms = n, .category_remaining_ms = 2 * n, .saved_at = n});
        rows.character_aura.push_back({.aura_index = i, .spell_id = number, .caster_guid = 0xF130'0000'0000'0000U + static_cast<std::uint64_t>(n),
            .item_id = i % 2 == 0 ? std::nullopt : std::optional{n}, .stack_count = 2, .charges = i, .max_duration_ms = -1, .remaining_ms = n});
        if (i % 2 == 0)
            rows.character_aura_effect.push_back({.aura_index = i, .effect_index = small(3), .base_points = -number, .periodic_time_ms = 1000});
        if (version == link::Expansion::classic)
            rows.character_skill_forgotten.push_back({.skill_id = i, .skill_value = number});
        if (last)
        {
            rows.character_equipment_set.push_back({.set_index = i, .set_id = std::int64_t{character} * 100 + (i + n) % 6, .name = "Épée", .icon_name = "i", .ignore_mask = i});
            rows.character_equipment_set_item.push_back({.set_index = i, .equip_slot = small(19), .item_id = n});
        }
    }
    if (n % 3 == 0)
        rows.character_corpse.reset();
    else
    {
        auto& corpse = rows.character_corpse.emplace();
        corpse.corpse_id = std::int64_t{character} * 1'000'000 + n;
        corpse.map_id = number;
        corpse.pos_x = static_cast<double>(n) / 3;
        corpse.corpse_type = small(3);
        corpse.phase_mask = last ? 0xFFFF'FFFFU : 1U;
        corpse.created_at = n;
    }
    msg::rows::sort(rows);
}

} // namespace cm::vault::test
