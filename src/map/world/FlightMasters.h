// SPDX-License-Identifier: MIT
// What the clients ask of a master of the taxis, and which nodes a character knows.
//
//   a new character   knows the nodes of its race, the two its side has first in Outland, and a death knight those of the two old continents. Given at
//                     its first entry with the client's data; kept in its rows
//   it talks          to a master whose node it does not know: it learns it, and no map comes; else the map, with those it knows
//   it asks to go     the nodes are its client's, all of them checked: it knows them, a path leads from each to the next, the first is that of this master
//
// The masters are creatures: none is here yet, and who asks one that is not there is told so. Until then a game master's `.taxi` opens the map, its player
// standing for the master of the nearest node: all that follows is then what the clients do with a real one.
//
//   .taxi              the map of the taxis, by the nearest node: one learns it first
//   .taxi stormwind    to fly there, known or not, from the nearest node, where one is put first; paid as any flight. Or the number of a node
//   .taxi stop         to be put at the next node
//   .taxi learn all    or one, by its name or its number
#pragma once

#include "map/world/MapCopy.h"

#include <cstdint>

namespace cm::map::world
{

[[nodiscard]] bool knows_node(MapCopy const& m, entt::entity who, std::uint32_t node);
// False: it did already. Kept with its next save.
bool learn_node(MapCopy& m, entt::entity who, std::uint32_t node);

} // namespace cm::map::world
