// SPDX-License-Identifier: MIT
// The objects of the world on a map: for now, those that a player's spell sets there (the flag of a duel). Their fields are the map's, as anyone's
// (MapCopy::set()); how one is placed is here, for who comes to see it.
#pragma once

#include "game/client/packets/Objects.h"
#include "map/world/MapCopy.h"
#include "terrain/Models.h"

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

// Does such an object hide from a spell what is behind it? Measured on the official servers of 3.x; the few cases of 2.x agree, 1.x is not known:
//   a door (0)          closed, it hides; open, either way, it does not, whatever it is made of
//   a building          hides by its walls, as those of the scenery do: the gates and the towers of a battlefield (33). Broken, it is told with
//                       another look, and hides by that one's. The ships are taken for the same: not measured
//   anything else       never, however large, though a body is stopped by it: fires, banners, meeting stones, tents, buttons, chests
[[nodiscard]] constexpr bool hides_the_sight(std::uint8_t type, std::uint8_t state, bool building) noexcept
{
    constexpr std::uint8_t door = 0;
    return type == door ? state == client::object_state::closed : building;
}
// One of those that hide is between these two points. Never without the client's models of them (Tables::objects()).
[[nodiscard]] bool an_object_hides(MapCopy const& m, terrain::Vec const& from, terrain::Vec const& to);

void play_its_end(MapCopy& m, entt::entity object); // before the eyes of those around; then whoever asked removes it

} // namespace cm::map::world
