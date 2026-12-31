// SPDX-License-Identifier: MIT
// The flights: the nodes, the paths between them, their prices and their points, as the client's data give them; and what those do not say, tables of ours:
// where a flight of several paths leaves one for the next, what carries whom, how fast (rules/Tables.h: flight_junction, flight_mount).
//
// A flight by several nodes is one curve: it does not go down to those between its two ends, but cuts above them. Each path is paid when it begins.
#pragma once

#include "game/movement/Point.h"
#include "gamedata/ClientData.h"

#include <cm/bytes/Expected.h>
#include <cm/link/Expansion.h>
#include <cm/link/msg/Realm.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cm::gamedata
{

struct FlightNode
{
    std::uint32_t id = 0;
    std::uint32_t map = 0;
    movement::Point at;
    std::uint32_t horde_mount = 0; // creatures. Of neither: no master of taxis is there, but the end of a ship's way, of a quest's flight
    std::uint32_t alliance_mount = 0;

    [[nodiscard]] bool has_master() const noexcept { return horde_mount != 0 || alliance_mount != 0; }
};

struct FlightPoint
{
    std::uint32_t map = 0;
    movement::Point at;
};

struct FlightPath
{
    std::uint32_t id = 0;
    std::uint32_t from = 0;
    std::uint32_t to = 0;
    std::uint32_t price = 0; // in copper, without any discount
    std::vector<FlightPoint> points;
    double yards = 0; // from point to point; from map to map: nothing
};

// How many of its first points a path leaves out when the flight comes from another, and of its last ones when it goes on by another.
struct FlightJunction
{
    std::uint32_t from_start = 0;
    std::uint32_t from_end = 0;

    friend bool operator==(FlightJunction const&, FlightJunction const&) = default;
};
using FlightJunctions = std::map<std::uint32_t, FlightJunction>; // by path

struct FlightMount
{
    std::uint32_t display = 0;
    double speed = 0; // in yards a second; 0: that of the rule flight.speed

    friend bool operator==(FlightMount const&, FlightMount const&) = default;
};
using FlightMounts = std::map<std::uint32_t, FlightMount>; // by creature

// The texts data/flight_junctions.txt and data/flight_mounts.txt, that say how they are written; the error says which line.
[[nodiscard]] cm::expected<std::array<FlightJunctions, link::expansion_count>, std::string> read_flight_junctions(std::string_view text);
[[nodiscard]] cm::expected<std::array<FlightMounts, link::expansion_count>, std::string> read_flight_mounts(std::string_view text);

struct FlightCourse
{
    struct Stage // one of its paths
    {
        std::uint32_t path = 0;
        std::uint32_t to = 0;    // its node
        std::uint32_t price = 0; // in copper, without any discount: due when it begins
        std::size_t leg = 0;     // where it begins: of that part, that point
        std::size_t point = 0;
    };
    struct Leg // on one map: a loading screen from each to the next
    {
        std::uint32_t map = 0;
        std::vector<movement::Point> points;
    };
    std::vector<Stage> stages;
    std::vector<Leg> legs;
};

class Flights
{
public:
    Flights() = default; // none is known
    Flights(std::vector<FlightNode> nodes, std::vector<FlightPath> paths);
    [[nodiscard]] static cm::expected<Flights, std::string> read(ClientData& client);

    [[nodiscard]] FlightNode const* node(std::uint32_t id) const;
    [[nodiscard]] FlightPath const* path(std::uint32_t from, std::uint32_t to) const; // of several, the one the clients take
    [[nodiscard]] FlightPath const* path(std::uint32_t id) const;
    [[nodiscard]] std::map<std::uint32_t, FlightNode> const& nodes() const noexcept { return m_nodes; }

    // Who goes there: the clients leave out of their ways the masters of the other side.
    [[nodiscard]] static bool serves(FlightNode const& node, link::Faction side) noexcept;
    // The creature that carries who leaves from there; that of the other side where its own has none. 0: nobody is carried from there.
    [[nodiscard]] static std::uint32_t mount(FlightNode const& node, link::Faction side) noexcept;
    // The nearest master's of that side; null: none on this map, or `within` these yards.
    [[nodiscard]] FlightNode const* nearest(std::uint32_t map, movement::Point const& at, link::Faction side, double within) const;

    // The nodes to go by, the first and the last with them, as the clients choose: the path between the two if there is one, even the longer way;
    // else the shortest. `allowed`: whether one may go by that node, or to it. Empty: there is no way, or it is there already.
    [[nodiscard]] std::vector<std::uint32_t> route(std::uint32_t from, std::uint32_t to, link::Faction side, std::function<bool(std::uint32_t node)> const& allowed) const;

    // The flight by these nodes. Nothing: two that follow each other have no path, or one without points.
    [[nodiscard]] std::optional<FlightCourse> course(std::span<std::uint32_t const> nodes, FlightJunctions const& junctions) const;
    // Where the path is not among the junctions: up to its first point more than 20 yards from its node.
    [[nodiscard]] FlightJunction usual_junction(FlightPath const& path) const;

private:
    std::map<std::uint32_t, FlightNode> m_nodes;
    std::map<std::uint32_t, FlightPath> m_paths;
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> m_between; // the path from a node to another
};

// What is paid of a price: `discount` between 0 and 1, by the reputation of who asks. Rounded as the clients show it: of 104.5, 104; of 313.5, 314.
[[nodiscard]] std::uint32_t flight_price(std::uint32_t price, float discount) noexcept;

} // namespace cm::gamedata
