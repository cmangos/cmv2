// SPDX-License-Identifier: MIT
// The clock of each client, asked every 10 seconds since 2.4.3: 1.12.1 has no such question.
#pragma once

#include "map/world/MapCopy.h"

namespace cm::map::world
{

// Our clock less its client's, by the answer that came back the fastest. Nothing: none came.
[[nodiscard]] std::optional<std::uint32_t> measured_delta(MapCopy const& m, entt::entity who);

// How long what we say takes to its client: half of the shortest way there and back, on any map; a second at most. 0: nobody measured it (1.12.1).
[[nodiscard]] std::uint32_t one_way_ms(MapCopy const& m, entt::entity who);

} // namespace cm::map::world
