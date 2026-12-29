// SPDX-License-Identifier: MIT
// What the players show: a gesture, a dance, how they stand or sit.
#pragma once

#include "map/world/MapCopy.h"

namespace cm::map::world
{

// 0: it stands; 1: it sits.
void stand(MapCopy& m, entt::entity who, std::uint8_t state);
[[nodiscard]] std::uint8_t stand_state(MapCopy const& m, entt::entity who);

} // namespace cm::map::world
