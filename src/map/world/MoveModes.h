// SPDX-License-Identifier: MIT
// How one moves for a time, whatever its speed: on the water, falling slowly, above the ground. By its auras (Slow Fall, Levitate, Water Walking); a ghost
// walks on the water too. Its client is ordered, obeys, and says it; the others are told then. They add up: the last that gives one takes it away.
#pragma once

#include "map/world/MapCopy.h"

namespace cm::map::world
{

// Made again from its auras; orders what changed.
void refresh_move_modes(MapCopy& m, entt::entity who);
// It is a ghost, or no more.
void walks_as_a_ghost(MapCopy& m, entt::entity who, bool on);

} // namespace cm::map::world
