// SPDX-License-Identifier: MIT
// What acts on a unit without a cast: the passives it knows, those of its form, those of what it wears. For Auras.cpp; the others: Auras.h.
#pragma once

#include "map/world/Auras.h"

#include <array>
#include <cstdint>

namespace cm::map::world
{

// Its amounts for who is of this level, without what a power adds.
[[nodiscard]] std::array<std::int32_t, 3> amounts_of(gamedata::Spell const& spell, std::uint8_t level, spells::Modifiers const* modifiers);
void add_own(MapCopy& m, entt::entity who, gamedata::Spell const& spell, Aura::Origin origin, WornSpell const& worn = {});

} // namespace cm::map::world
