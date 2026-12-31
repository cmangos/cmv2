// SPDX-License-Identifier: MIT
#include "game/spells/Enemies.h"

#include "game/spells/Attributes.h"
#include "game/spells/Targets.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace cm::spells
{

namespace
{

constexpr std::uint8_t on_the_ground = 27; // Spell::effect

// Those that are done to the units there: not what sets something there, nor what is kept around someone, nor what casts another spell.
bool is_for_units(std::uint8_t effect) noexcept
{
    switch (effect)
    {
    case 0:
    case 18: // the dead
    case on_the_ground:
    case 28:
    case 35:
    case 50:
    case 64:
    case 65:
    case 113:
    case 119:
    case 128:
    case 129:
    case 143: return false;
    default: return true;
    }
}

} // namespace

Around enemies_of(gamedata::Spell const& spell, std::size_t effect) noexcept
{
    if (!is_for_units(spell.effect.at(effect)) || spell.effect_chain_targets.at(effect) > 1)
        return Around::nobody;
    auto const a = spell.implicit_target_a.at(effect);
    auto const b = spell.implicit_target_b.at(effect);
    auto const is = [&](std::uint8_t first, std::uint8_t second) { return a == first && b == second; };
    constexpr std::uint8_t there = 16; // the enemies there
    if (is(15, 0) || is(22, 15) || is(18, there))
        return Around::caster;
    if (is(53, there) || is(63, there) || is(87, there))
        return Around::target;
    if (is(there, 0))
        return Around::place;
    if (is(76, there))
        return Around::channel;
    if (is(24, 0) || is(54, 0) || is(104, 0))
        return Around::front;
    return Around::nobody;
}

Around ground_of(gamedata::Spell const& spell, std::size_t effect) noexcept
{
    if (spell.effect.at(effect) != on_the_ground)
        return Around::nobody;
    auto const a = spell.implicit_target_a.at(effect);
    auto const b = spell.implicit_target_b.at(effect);
    if (a == 18 && b == 16)
        return Around::caster;
    return b == 0 && (a == 16 || a == 28) ? Around::place : Around::nobody;
}

bool ground_names_them(gamedata::Spell const& spell, std::size_t effect) noexcept
{
    return ground_of(spell, effect) != Around::nobody && spell.implicit_target_a.at(effect) != 28;
}

bool aims_at_a_place(gamedata::Spell const& spell) noexcept
{
    for (std::size_t i = 0; i < spell.effect.size(); ++i)
        if (enemies_of(spell, i) == Around::place || ground_of(spell, i) == Around::place)
            return true;
    return false;
}

Jumping jumping_of(gamedata::Spell const& spell, std::size_t effect) noexcept
{
    auto const most = spell.effect_chain_targets.at(effect);
    auto const a = spell.implicit_target_a.at(effect);
    bool const heals = a == 45;
    if (most <= 1 || !is_for_units(spell.effect.at(effect)) || (a != 6 && !heals) || spell.implicit_target_b.at(effect) != 0)
        return {};
    bool const from_caster = (spell.attributes_ex_b & attribute_ex_b::jumps_from_caster) != 0;
    return {.most = most, .left = spell.effect_chain_amplitude.at(effect), .heals = heals, .from_caster = from_caster,
        .in_front = from_caster || (spell.attributes_ex_d & attribute_ex_d::jumping_missile) != 0};
}

float jump_distance(link::Expansion version, bool heals, float yards) noexcept
{
    return heals && version >= link::Expansion::wotlk ? yards * 1.25F : yards;
}

double part_for_each(link::Expansion version, std::size_t count, double whole) noexcept
{
    auto const all = static_cast<double>(count);
    return version < link::Expansion::wotlk || whole <= 0 || all <= whole ? 1 : whole / all;
}

bool within_angle(float orientation, float dx, float dy, double degrees) noexcept
{
    auto const length = std::hypot(static_cast<double>(dx), static_cast<double>(dy));
    if (length < 0.01 || degrees >= 360)
        return true; // at the same place
    auto const ahead = (std::cos(static_cast<double>(orientation)) * static_cast<double>(dx) + std::sin(static_cast<double>(orientation)) * static_cast<double>(dy)) / length;
    return ahead >= std::cos(std::max(degrees, 0.0) / 360 * std::numbers::pi) - 1e-6;
}

} // namespace cm::spells
