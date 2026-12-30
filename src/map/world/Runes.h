// SPDX-License-Identifier: MIT
// The six runes of a death knight: ready, or coming back ten seconds after they were spent. 3.3.5a alone.
#pragma once

#include "game/client/packets/Spells.h"
#include "game/spells/Checks.h"
#include "map/world/MapCopy.h"

#include <array>
#include <optional>

namespace cm::map::world
{

// Nothing: it has none.
[[nodiscard]] std::optional<spells::Runes> runes_of(MapCopy const& m, entt::entity who);
// So many of each kind, for a cast; `go` tells its client.
void take_runes(MapCopy& m, entt::entity who, std::array<std::uint8_t, 3> const& asked, client::SpellGo& go);

} // namespace cm::map::world
