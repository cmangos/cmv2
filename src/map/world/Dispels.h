// SPDX-License-Identifier: MIT
// To take auras away from someone, or to steal them: the effects 38 (by dispel type), 108 (by mechanic) and 126 (3.3.5a, 2.4.3: a mage's theft).
//
//   which      that were cast. By dispel type: of magic, the harmful ones of a friend, the helpful ones of an enemy; of any other type, whatever they do.
//              By mechanic: all that have it. To steal: the helpful ones, but those that say they cannot be
//   how many   a try for each point of the effect, one at the least; each on one of those that are left, at random, and for one of its stacks
//   it stays   by the talents of who put it, and by what its target has against its enemies (aura 235)
//   told       each effect by itself: the auras (3.3.5a), then what went, then what stayed. The thief has its own after that
//   stolen     one stack, for what was left of it and two minutes at the most
//
// Measured in 3.x: 1,058 auras of several stacks lost one to a spell of one point, 12 went whole, all of one spell of a creature; 1,344 thefts of one stack;
// the order, always the same; 3 % that stay, all of spells that a talent protects. Supposed: that they are chosen at random, and 1.12.1.
#pragma once

#include "gamedata/Spells.h"
#include "map/world/MapCopy.h"

#include <cstddef>
#include <cstdint>

namespace cm::map::world
{

[[nodiscard]] bool takes_auras_away(std::uint8_t effect) noexcept; // Spell::effect

// An effect of these three. `points`: its amount.
void take_auras_away(MapCopy& m, entt::entity by, entt::entity on, gamedata::Spell const& spell, std::size_t effect, std::int32_t points);

// Of the effects of the spell that take auras away, those that would find one: a bit each. For TargetState::to_dispel.
[[nodiscard]] std::uint8_t would_take_away(MapCopy const& m, entt::entity by, entt::entity on, gamedata::Spell const& spell);

} // namespace cm::map::world
