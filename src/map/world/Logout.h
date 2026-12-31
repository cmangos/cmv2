// SPDX-License-Identifier: MIT
// Leaving: 20 seconds (rules/Rules.h), seated and rooted; at once for a game master, and on a taxi. A player whose client is gone leaves at once: that is not
// said here, it is removed.
#pragma once

#include "map/world/MapCopy.h"

namespace cm::map::world
{

[[nodiscard]] bool is_leaving(MapCopy const& m, entt::entity who);

} // namespace cm::map::world
