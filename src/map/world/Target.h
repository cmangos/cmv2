// SPDX-License-Identifier: MIT
// Whom a player has taken as its target: its client says it, whoever sees the player knows it (the target of a target), and `.distance` says how
// far it is. It may be one that the player does not see: a member of its group, clicked in its list.
#pragma once

#include "map/world/MapCopy.h"

#include <cstdint>

namespace cm::map::world
{

[[nodiscard]] std::uint64_t target_of(MapCopy const& m, entt::entity who); // 0: none

} // namespace cm::map::world
