// SPDX-License-Identifier: MIT
// The objects of the world on a map: for now, those that a player's spell sets there (the flag of a duel). Their fields are the map's, as anyone's
// (MapCopy::set()); how one is placed is here, for who comes to see it.
#pragma once

#include "game/client/packets/Objects.h"
#include "map/world/MapCopy.h"

#include <string_view>

namespace cm::map::world
{

struct Object // with it: neither Player, nor Client, nor Sight. Its fields are an object's: never ask it for a unit's
{
    client::PlacedObject placed;
    std::uint8_t type = 0;
};

struct ObjectKind
{
    std::uint32_t entry = 0;
    std::uint8_t type = 0;
    std::uint32_t display = 0;
    std::string_view name;
    std::uint32_t faction = 0; // 0: that of who makes it, whom it names
};
// Its number is that of the spell that sets it, its look is a rule of the server.
[[nodiscard]] ObjectKind duel_flag(MapCopy const& m);

// Appears before the eyes of those around, at the end of the turn. `maker` made it: a level above.
entt::entity set_object(MapCopy& m, ObjectKind const& kind, Place const& at, entt::entity maker);
void play_its_end(MapCopy& m, entt::entity object); // before the eyes of those around; then whoever asked removes it

} // namespace cm::map::world
