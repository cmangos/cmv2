// SPDX-License-Identifier: MIT
// The ways of the ships, the zeppelins, the elevators and the trams, as the client's data give them. They do not say which of them there are, nor where an
// elevator is, nor how fast a ship goes: that is of the world.
#pragma once

#include "game/movement/LiftPath.h"
#include "game/movement/ShipPath.h"
#include "gamedata/ClientData.h"

#include <cm/bytes/Expected.h>

#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace cm::gamedata
{

class Transports
{
public:
    Transports() = default; // none is known
    [[nodiscard]] static cm::expected<Transports, std::string> read(ClientData& client);

    // The points of a path (a number of the clients' TaxiPath table, that the ship's template has). None: there is no such path.
    [[nodiscard]] std::span<movement::ShipNode const> ship(std::uint32_t path) const;
    // By the number of the template of the elevator. None: it does not move.
    [[nodiscard]] std::span<movement::LiftStep const> lift(std::uint32_t entry) const;

private:
    std::map<std::uint32_t, std::vector<movement::ShipNode>> m_ships;
    std::map<std::uint32_t, std::vector<movement::LiftStep>> m_lifts;
};

} // namespace cm::gamedata
