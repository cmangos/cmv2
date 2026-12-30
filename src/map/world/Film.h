// SPDX-License-Identifier: MIT
// The film of its race, or of its class, the first time a character plays. Its client shows it in place of the end of its loading screen;
// the player is rooted meanwhile, and freed when its client says that it is over, seen to its end or
// not; or after five minutes.
#pragma once

#include "map/world/MapCopy.h"

namespace cm::map::world
{

// The one it is to see as it comes in; 0: none.
[[nodiscard]] std::uint32_t film_of(MapCopy const& m, entt::entity who);

} // namespace cm::map::world
