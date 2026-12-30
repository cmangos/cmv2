// SPDX-License-Identifier: MIT
// The characteristics, in the fields its client reads them from.
#pragma once

#include "game/stats/Stats.h"
#include "map/world/MapCopy.h"

namespace cm::map::world
{

void show_stats(MapCopy& m, entt::entity who, cm::stats::Stats const& stats);

} // namespace cm::map::world
