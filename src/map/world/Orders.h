// SPDX-License-Identifier: MIT
// What its client is ordered to do of its movement: to stand rooted, to walk again. It says when it obeyed; one that does not say within
// three seconds (WorldRules) stands where it was all the same.
#pragma once

#include "map/world/MapCopy.h"

namespace cm::map::world
{

void order_root(MapCopy& m, entt::entity who, bool root);
// If it is ordered to stand rooted in what follows of this turn, its client hears of it behind the fields that change with it, not before.
void root_behind_the_fields(MapCopy& m, entt::entity who);
// The number of its next order, whatever its kind: from 0 on each map.
std::uint32_t next_order(MapCopy& m, entt::entity who);
// Its client said it stands: it does not walk any more.
[[nodiscard]] bool stands_rooted(MapCopy const& m, entt::entity who);

} // namespace cm::map::world
