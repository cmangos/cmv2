// SPDX-License-Identifier: MIT
// What its client is ordered to do of its movement: to stand rooted, to walk again. It says when it obeyed; one that does not say within
// three seconds (WorldRules) stands where it was all the same.
#pragma once

#include "map/world/MapCopy.h"

namespace cm::map::world
{

void order_root(MapCopy& m, entt::entity who, bool root);
// Its client said it stands: it does not walk any more.
[[nodiscard]] bool stands_rooted(MapCopy const& m, entt::entity who);

} // namespace cm::map::world
