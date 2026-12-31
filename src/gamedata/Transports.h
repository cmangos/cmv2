// SPDX-License-Identifier: MIT
// The ways of the ships, the zeppelins, the elevators and the trams, as the client's data give them. They do not say which of them there are, nor where an
// elevator is, nor how fast a ship goes: that is of the world. The ships are a rule of the game until there is a world (data/ships.txt).
#pragma once

#include "game/movement/LiftPath.h"
#include "game/movement/ShipPath.h"
#include "gamedata/ClientData.h"

#include <cm/bytes/Expected.h>

#include <array>
#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cm::gamedata
{

struct ShipKind
{
    std::uint32_t path = 0;
    std::uint32_t speed = 0;        // yards a second: the clients are told whole numbers
    std::uint32_t acceleration = 0; // yards a second, each second
    std::uint32_t display = 0;
    std::uint32_t rocks = 0; // a number of the clients' TransportPhysics table; 0: the water does not rock it
    std::string name;

    friend bool operator==(ShipKind const&, ShipKind const&) = default;
};
using ShipKinds = std::map<std::uint32_t, ShipKind>; // by the number of the template of the ship
[[nodiscard]] cm::expected<std::array<ShipKinds, link::expansion_count>, std::string> read_ship_kinds(std::string_view text);

class Transports
{
public:
    Transports() = default; // none is known
    [[nodiscard]] static cm::expected<Transports, std::string> read(ClientData& client);
    explicit Transports(std::map<std::uint32_t, std::vector<movement::ShipNode>> ships) : m_ships(std::move(ships)) {} // a test's

    // The points of a path (a number of the clients' TaxiPath table, that the ship's template has). None: there is no such path.
    [[nodiscard]] std::span<movement::ShipNode const> ship(std::uint32_t path) const;
    // By the number of the template of the elevator. None: it does not move.
    [[nodiscard]] std::span<movement::LiftStep const> lift(std::uint32_t entry) const;

private:
    std::map<std::uint32_t, std::vector<movement::ShipNode>> m_ships;
    std::map<std::uint32_t, std::vector<movement::LiftStep>> m_lifts;
};

} // namespace cm::gamedata
