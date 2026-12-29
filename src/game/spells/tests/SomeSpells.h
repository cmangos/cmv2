// SPDX-License-Identifier: MIT
// The tables of a test: a few rows as the clients have them, and spells made on the spot.
#pragma once

#include "gamedata/SpellTables.h"

#include <cstdint>
#include <utility>
#include <vector>

namespace cm::spells::test
{

inline gamedata::SpellData some_data(link::Expansion version = link::Expansion::wotlk)
{
    using namespace gamedata;
    SpellData data;
    data.version = version;
    data.cast_times = Table<SpellCastTime>{{
        {.id = 1},
        {.id = 5, .base = 2000, .minimum = 2000},
        {.id = 14, .base = 3000, .minimum = 3000},
        {.id = 16, .base = 1500, .minimum = 1500},
        {.id = 22, .base = 2500, .minimum = 2500},
        {.id = 33, .base = 5125, .per_level = -125, .minimum = 3000},
        {.id = 100, .base = -1000000},
    }};
    data.durations = Table<SpellDuration>{{
        {.id = 9, .base = 30000, .most = 30000},
        {.id = 21, .base = -1, .most = -1},
        {.id = 39, .base = 2000, .most = 2000},
        {.id = 165, .base = 6000, .most = 21000},
        {.id = 427, .base = -600000, .per_level = 60000, .most = 600000},
    }};
    data.radii = Table<SpellRadius>{{
        {.id = 14, .base = 8, .most = 8},
        {.id = 99, .base = 5, .per_level = 0.5F, .most = 20},
    }};
    data.ranges = Table<SpellRange>{{
        {.id = 1},
        {.id = 2, .most = 5, .most_friend = 5, .flags = SpellRange::melee},
        {.id = 4, .most = 30, .most_friend = 30},
        {.id = 34, .least = 8, .least_friend = 8, .most = 25, .most_friend = 25},
        {.id = 114, .most = 35, .most_friend = 35, .flags = SpellRange::ranged},
        {.id = 162, .most = 20, .most_friend = 30},
    }};
    data.categories = Table<SpellCategory>{{
        {.id = 47},
        {.id = 170, .flags = SpellCategory::by_weapon_speed},
        {.id = 351, .flags = SpellCategory::every_spell},
    }};
    data.rune_costs = Table<SpellRuneCost>{{
        {.id = 221, .unholy = 1, .runic_power = 100},
        {.id = 7, .unholy = 1, .frost = 1, .runic_power = 150},
    }};
    data.forms = Table<ShapeshiftForm>{{
        {.id = 1, .flags = 0x70},  // a cat
        {.id = 17, .flags = 0x07}, // the battle stance
        {.id = 18, .flags = 0x07}, // the defensive one
        {.id = 30, .flags = 0x01}, // stealth
    }};
    data.totem_categories = Table<TotemCategory>{{{.id = 2, .type = 2, .mask = 1}}};
    data.abilities = Table<SkillLineAbility>{{
        {.id = 1, .skill = 8, .spell = 133, .classes = 0x80},
        {.id = 2, .skill = 186, .spell = 2575},
        {.id = 3, .skill = 754, .spell = 20549, .races = 0x20},
    }};
    data.index();
    return data;
}

template <class F>
gamedata::Spell made(F&& with)
{
    gamedata::Spell spell;
    spell.id = 1000;
    spell.equipped_item_class = -1;
    std::forward<F>(with)(spell);
    return spell;
}

} // namespace cm::spells::test
