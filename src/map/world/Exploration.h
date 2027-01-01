// SPDX-License-Identifier: MIT
// The places of the world a player discovers by going there: its map shows them, its client says so, it earns experience by them (game/rewards/Explore.h). Kept
// in its rows, a bit each (character_bits). As the official servers do:
//
//   which place   the smallest it stands in, of a building or of the ground: the part of a zone, and not the zone with it. The terrain says it
//                 (terrain/Terrain.h); without it, nothing is discovered
//   when          it comes into it by itself, is sent there, or comes into the world there. Not while it is dead, a ghost, or on a taxi: then the place where
//                 it lives again, or lands
//   told          its name and what it earned in one packet, after the level it gained by it; its map and its experience in the same update. Who comes to a map
//                 is told before its client has its player, that knows the place already
//   no level      a place of none gives nothing, and is told all the same; so it is for who is of the last level. One below 0 is known to all the clients
//                 without going there: nothing is told, nothing is kept
//
// For a game master: .explore
#pragma once

#include "game/client/packets/Vitals.h"
#include "gamedata/Explorable.h"
#include "map/world/MapCopy.h"

#include <optional>

namespace cm::map::world
{

[[nodiscard]] bool has_explored(MapCopy const& m, entt::entity who, gamedata::Explorable const& place);
// It knows it from now on, or no more, and its map shows it; nothing is told, nothing is earned. False: it was so already, or its client has no place for it.
bool set_explored(MapCopy& m, entt::entity who, gamedata::Explorable const& place, bool known);

// For who tells its client where it is: it is about to be on this map, where it did not know the place. What it earns by it comes once its client has its
// player: before, it would not show the level it gained.
[[nodiscard]] std::optional<client::Discovery> discovery_at_arrival(MapCopy& m, entt::entity who);

} // namespace cm::map::world
