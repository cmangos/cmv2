// SPDX-License-Identifier: MIT
// The points of the clients' paths, as its table has them: those of the taxis (Flights.h) and those of the ships (Transports.h) together.
#pragma once

#include "gamedata/ClientData.h"

#include <cm/bytes/Expected.h>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace cm::gamedata
{

struct PathNode
{
    std::uint32_t id = 0;
    std::uint32_t path = 0;
    std::uint32_t index = 0;
    std::uint32_t map = 0;
    std::array<float, 3> at{};
    std::uint32_t flags = 0;   // 1: from there to the next at once; 2: a ship stops there
    std::uint32_t seconds = 0; // how long it stops

    static constexpr auto table()
    {
        return describe("dbc_taxi_path_node", column<&PathNode::path>("PathID"), column<&PathNode::index>("NodeIndex"), column<&PathNode::map>("ContinentID"),
            column<&PathNode::at>("Loc"), column<&PathNode::flags>("Flags"), column<&PathNode::seconds>("Delay"));
    }
};
[[nodiscard]] cm::expected<std::vector<PathNode>, std::string> read_path_nodes(ClientData& client); // path by path, each in its order

} // namespace cm::gamedata
