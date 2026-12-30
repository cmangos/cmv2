// SPDX-License-Identifier: MIT
// How fast the players go: the official speeds, changed by what acts on them. The client is ordered, and goes so once it obeys; the others
// are told at once.
#pragma once

#include "map/world/MapCopy.h"

#include <array>

namespace cm::map::world
{

[[nodiscard]] std::array<float, 8> speeds_of(MapCopy const& m, entt::entity who); // as client::Movement::speeds
// Made again from its auras; tells what changed.
void refresh_speeds(MapCopy& m, entt::entity who);

} // namespace cm::map::world
