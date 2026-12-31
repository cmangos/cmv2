// SPDX-License-Identifier: MIT
// The ships and the zeppelins. Which ones sail is a rule of the game (rules/Tables.h, ship), their ways are of the client's data: without these, none.
//
//   where one is   a matter of the clock alone, that the whole realm shares (movement/ShipPath.h): the clients work it out as we do, from the time they
//                  are told with its creation, and are told nothing more. It is on one map at a time, where an entity stands for it
//   who sees it    whoever is within the rule sight.transport of it, looked at once a second; and whoever is aboard, or sees somebody who is: it is told of
//                  the ship before its passengers, and loses it after them. A client that knows a passenger and not what carries it ends (2.4.3)
//   it leaves      for another map, at the end of a leg of its way: whoever sees it is told at once that it is gone. Those aboard went before: Aboard.h
//
// Not here: the elevators and the trams, that stand somewhere in the world; the crews.
#pragma once

#include "game/client/packets/Objects.h"
#include "game/movement/ShipPath.h"
#include "gamedata/Transports.h"
#include "map/world/MapCopy.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cm::rules
{
struct Game;
} // namespace cm::rules

namespace cm::map::world
{

struct Ship // of the realm
{
    std::uint32_t entry = 0; // its kind: there is one of each
    std::uint64_t guid = 0;  // the same on all its maps
    gamedata::ShipKind kind;
    std::vector<movement::ShipNode> nodes;
    movement::ShipPath path;
};

struct Fleet // in Shared; fleet_of() alone looks at it
{
    std::shared_ptr<Tables const> tables; // what it was made of
    std::shared_ptr<rules::Game const> own;
    bool made = false;
    std::vector<std::shared_ptr<Ship const>> ships; // by their numbers
};
[[nodiscard]] Fleet const& fleet_of(Shared& shared); // made again when its rules, or the client's data, are others: a ship that is the same stays the same

struct Sailing // of the entity of a ship. With it: neither Player, nor Client, nor Sight
{
    std::shared_ptr<Ship const> ship;
    Place place; // as this turn has it, when somebody is aboard; else since a second at most
};

[[nodiscard]] Place place_of(movement::ShipPath::Ship const& at) noexcept;
// The ground beside the nearest place where it stops on this map; Quays.cpp. Nothing: it stops at none that our terrain knows, or there is no terrain.
[[nodiscard]] std::optional<Place> quay_near(MapCopy const& m, Ship const& ship, Place const& near);
// Those that are on this map by now have their entity.
void launch(MapCopy& m);
// Which ones it sees from now on, and no more.
void look_for_ships(MapCopy& m, Link const& viewer);
// As `viewer` is told of it now: the time is that of its clock when its client reads it.
struct ShipTold
{
    client::PlacedObject placed;
    client::ObjectValues values;
};
[[nodiscard]] ShipTold ship_told(MapCopy const& m, entt::entity viewer, entt::entity ship);
// For who asks what this kind is; its client keeps the ship still until then. Nothing: it is no ship.
[[nodiscard]] std::optional<client::ObjectAnswer> ship_answer(Shared& shared, std::uint32_t entry);

} // namespace cm::map::world
