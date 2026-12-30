// SPDX-License-Identifier: MIT
// The corpses of the players: what is left where one died, once it is a ghost. The first thing on a map that is no player, and nothing more
// than that: neither a creature nor an object of the world.
//
//   where it is   in the rows of its player (character_corpse), kept with it: found again there whenever its player comes back
//   on the map    one entity, seen by all, as long as its player is in the world, wherever that one is. A map where nobody is ends, with the
//                 corpses on it: they are laid again when somebody comes. Its player gone out of the world, it is gone too: nobody could
//                 bring back one who is not there
//   the bones     what it is once its player lives again: for an hour, or until the map ends. Of the map alone, in no row
//   its number    given by the store beforehand, never twice (World::give_corpse_numbers)
#pragma once

#include "game/items/Ids.h"
#include "map/world/MapCopy.h"

#include <map>
#include <set>

namespace cm::map::world
{

struct Corpse // with it: neither Player, nor Client, nor Sight. Its fields are a corpse's: never ask it for a unit's
{
    Guid owner = 0;
    link::Faction side = link::Faction::alliance;
    bool bones = false;
};

struct Bodies // of a realm: Shared
{
    items::Ids numbers; // for those to come
    std::map<std::uint32_t, std::set<Guid>> lying; // by map: those of the players in the world
};

// Its rows say that it has one: on its map from now on, if there is such a map.
void lay_body(MapCopy& m, entt::entity owner);
// The map has just been made.
void lay_bodies(MapCopy& m);
// Its player lives again: its rows have none any more.
void leave_bones(MapCopy& m, entt::entity owner);
// Its player goes out of the world.
void take_body(MapCopy& m, entt::entity owner);

} // namespace cm::map::world
