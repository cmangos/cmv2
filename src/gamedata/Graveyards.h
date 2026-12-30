// SPDX-License-Identifier: MIT
// Where the dead come back. The client says where the graveyards are, not whom they serve: that is of the world's database. Until there is
// one, whoever runs the server may write it in graveyards.txt, beside client.db; none comes with the server. A line for each link; # begins a
// remark:
//
//     tbc,wotlk 10 3 alliance        the games (vanilla, tbc, wotlk; * for all), the zone, the graveyard (dbc_world_safe_locs), and for whom: alliance, horde, both
//
// Without it, or in a zone it does not name: the nearest one of the same map, whoever it serves.
#pragma once

#include "gamedata/ClientData.h"

#include <cm/bytes/Expected.h>
#include <cm/link/Expansion.h>
#include <cm/link/msg/Realm.h>

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace cm::gamedata
{

struct Graveyard
{
    std::uint32_t id = 0;
    std::uint32_t map = 0;
    float x = 0;
    float y = 0;
    float z = 0;

    friend bool operator==(Graveyard const&, Graveyard const&) = default;
};

class Graveyards
{
public:
    Graveyards() = default; // none is known
    explicit Graveyards(std::vector<Graveyard> all) : m_all(std::move(all)) {}
    [[nodiscard]] static cm::expected<Graveyards, std::string> read(ClientData& client);

    // Whom they serve, of one game. The error says which line, and nothing is changed; a graveyard that the client does not know is left out.
    [[nodiscard]] cm::expected<void, std::string> serve(std::string_view text, link::Expansion version);
    [[nodiscard]] cm::expected<void, std::string> serve_from(std::filesystem::path const& file, link::Expansion version);

    // Null: none on this map.
    [[nodiscard]] Graveyard const* nearest(std::uint32_t map, std::uint32_t zone, float x, float y, float z, link::Faction side) const;
    [[nodiscard]] bool knows_whom_they_serve() const noexcept { return !m_zones.empty(); }

private:
    struct Served
    {
        std::size_t graveyard = 0; // among m_all
        bool alliance = false;
        bool horde = false;
    };
    std::vector<Graveyard> m_all;
    std::map<std::uint32_t, std::vector<Served>> m_zones;
};

} // namespace cm::gamedata
