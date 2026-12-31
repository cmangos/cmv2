// SPDX-License-Identifier: MIT
// A player on a taxi: from node to node, by the paths of the client's data (gamedata/Flights.h). Its client flies it by itself along one smooth curve
// for each map, that it is given once; the server knows where it is at each turn, and says nothing more of it before the end.
//
//   it leaves     its client loses the control, twice as the official servers told it, then the map of the taxis closes, then it goes, for all who see it;
//                 the mark of a flight and the mount are in its fields. Whoever comes to see it on its way is told of the whole curve, and since when
//   it pays       each path when it begins, above the node where it leaves the one before. All of them must be affordable when it leaves; what it lacks
//                 later, it does not pay
//   another map   at the end of the curve it goes there, by a loading screen, to the first point the path has there, and flies on once its client is ready
//   it lands      when the server's clock says so: its client never has to. The control is given back, it stops, it is put where the node is
//   broken off    it dies, it is nailed down, it is sent elsewhere: it is where it was in the air, or where it is sent, and leads itself
//   it logs out   at once. It is kept where it is, with the nodes ahead of it: when it comes back it flies on from there, but to the next node only.
//                 As long as these are not kept (WorldRules::flights_kept), it comes back at that node
//
// Meanwhile what its client says of its movements is not heard, it casts nothing (Situation.cpp reads the mark), trades with nobody, is asked for no
// duel, and nobody strikes it.
#pragma once

#include "game/client/packets/Paths.h"
#include "game/client/packets/Taxi.h"
#include "game/movement/Point.h"
#include "map/world/MapCopy.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace cm::map::world
{

inline constexpr double by_a_master = 30; // yards: how near one is to the node it leaves from

struct FlightRequest
{
    std::span<std::uint32_t const> nodes; // where it is, those it goes by, where it goes
    bool visited = true;                  // by those it knows alone
};
// Why it may not leave; `leaves`: it may. How far it is from the first node is not looked at.
[[nodiscard]] client::TaxiReply flight_refusal(MapCopy const& m, entt::entity who, FlightRequest const& request);
// It leaves, and its client is told so. Else nothing changed, nothing was told: the answer is for whoever asked.
client::TaxiReply take_off(MapCopy& m, entt::entity who, FlightRequest const& request);

[[nodiscard]] bool is_flying(MapCopy const& m, entt::entity who);
// Nothing when it does not fly, or when it is the flight that takes it to another map.
void break_off_flight(MapCopy& m, entt::entity who);
// Put at the node it was to come to next. False: it does not fly.
bool land_at_the_next_node(MapCopy& m, entt::entity who);
// For the creation of who is on its way.
[[nodiscard]] std::optional<client::UnitPath> flight_of(MapCopy const& m, entt::entity who);

struct FlightFacts // for who tells of it
{
    std::uint32_t price = 0; // in all
    std::uint32_t ms = 0;    // of the curve it is on
    std::size_t paths = 0;
};
[[nodiscard]] std::optional<FlightFacts> flight_facts(MapCopy const& m, entt::entity who);

// Who flies along these points and is at `at`: which is the next one. `first`: it passed that one already. The last one at most.
[[nodiscard]] std::size_t next_point(movement::Point const& at, std::span<movement::Point const> points, std::size_t first);

} // namespace cm::map::world
