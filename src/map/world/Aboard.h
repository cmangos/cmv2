// SPDX-License-Identifier: MIT
// Who is aboard a ship. Its client says it: it boards and leaves by its own steps, and says where it is on the ship with each movement. Then the ship carries it.
//
//   its place     on the ship, as its client said it last. In the world, where the ship has it: counted again at each turn, so that all that asks where it is
//                 (who sees it, a spell, a blow) has it right, while it says nothing for as long as it stands still
//   it moves      only by its own steps: a cast, an aura that a step ends, look at where it stands aboard (footing())
//   it crosses    just before its ship leaves for another map, it goes there, by the loading screen of the ship; it comes aboard, wherever the ship is by then.
//                 When its client was so slow that the ship is gone again, it is put back where it boarded
//   it leaves the world   its place on its ship is kept, and where it last stood on the ground: where it boarded. When it comes back, it is aboard if its ship
//                 is on that very map then; else, or when that ship sails no more, it is where it boarded. Never above the sea
//   it dies       it lies there and is carried. A ghost could not come back to that corpse: once released it lives again, at its graveyard, as CMaNGOS does
//   it is led     by the server (a fear): it stays where it is, there is no ground to flee on
//
// A duel is not for there: its flag would stay behind.
#pragma once

#include "game/client/packets/Movement.h"
#include "map/world/MapCopy.h"
#include "map/world/Travel.h"

#include <cstdint>
#include <optional>

namespace cm::map::world
{

struct Aboard
{
    std::uint64_t ship = 0; // its GUID, on any map
    Place on;               // from its middle
    Destination ashore;     // where it last stood on the ground; the quay of the ship, for who came on its deck through the air
    std::uint32_t zone = 0; // and in which zone that was
};

[[nodiscard]] bool is_aboard(MapCopy const& m, entt::entity who);
// What carries it; `entity` null: nothing does.
[[nodiscard]] Link ship_of(MapCopy const& m, entt::entity who);
// Where it stands: on the ship, or in the world. Another place: it took a step.
[[nodiscard]] Place footing(MapCopy const& m, entt::entity who);
// For whoever is told how it moves; nothing: it is not aboard.
[[nodiscard]] std::optional<client::TransportPlace> berth_of(MapCopy const& m, entt::entity who);
// From the ship to the world, and back.
[[nodiscard]] Place carried(Place const& ship, Place const& on) noexcept;
[[nodiscard]] Place put_on(Place const& ship, Place const& in_the_world) noexcept;
// A place that a client said on a ship, in the world; nothing: there is no such ship here.
[[nodiscard]] std::optional<Place> in_the_world(MapCopy const& m, std::uint64_t ship, Place const& on);

// Its client says it is aboard: `said` then has its place in the world too. False: not aboard anything its client knows; nothing changed.
bool board(MapCopy& m, entt::entity who, client::MovementInfo& said);
void step_off(MapCopy& m, entt::entity who);
// The server moved it aboard.
void move_aboard(MapCopy& m, entt::entity who, Place const& in_the_world);

// --- For Transports.cpp ---

// Each turn: they are where their ships are, and cross when it is time.
void carry_passengers(MapCopy& m);
// This one goes, and they are still there.
void put_ashore(MapCopy& m, std::uint64_t ship);

// --- For Travel.cpp ---

enum class Berth : std::uint8_t
{
    here,
    coming, // in a moment
    gone,
};
struct Arrival
{
    Berth berth = Berth::gone;
    Place place; // in the world
};
// Of one on the road by its ship: whether that one is on the map where it goes.
[[nodiscard]] Arrival its_ship(MapCopy& road, entt::entity who);

} // namespace cm::map::world
