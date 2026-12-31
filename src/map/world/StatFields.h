// SPDX-License-Identifier: MIT
// The characteristics, in the fields its client reads them from.
#pragma once

#include "game/stats/Stats.h"
#include "map/world/MapCopy.h"

namespace cm::map::world
{

void show_stats(MapCopy& m, entt::entity who, cm::stats::Stats const& stats);
// Those among them that say how fast its powers come back, by the rules of its server. The client of 3.3.5a counts by itself with them between two
// updates: were they wrong, its bars would jump.
void show_regeneration(MapCopy& m, entt::entity who, cm::stats::Stats const& stats);

} // namespace cm::map::world
