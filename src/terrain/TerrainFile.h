// SPDX-License-Identifier: MIT
// Writes the terrain of a map (Format.h): its tiles, in any order, then the file's bytes. The same tiles give the same bytes.
#pragma once

#include "terrain/Format.h"

#include <cm/link/Expansion.h>

#include <array>
#include <cstdint>
#include <map>
#include <set>
#include <span>
#include <vector>

namespace cm::terrain
{

using Areas = std::array<std::uint16_t, chunk_count>; // by row then column
using Heights = std::array<float, height_count>;      // of a chunk, in the client's order (Format.h)

// Water, or lava, on some squares of a chunk.
struct WaterPiece
{
    std::uint8_t chunk = 0; // in its tile
    Liquid kind = Liquid::water;
    std::uint8_t row = 0; // its first square
    std::uint8_t column = 0;
    std::uint8_t rows = squares_side;
    std::uint8_t columns = squares_side;
    std::uint16_t type = 0;               // LiquidType's number
    float level = 0;                      // of all of it, without `levels`
    std::uint64_t squares = ~0ULL;        // those that have it, by the rows of the piece, from the lowest bit
    std::vector<float> levels = {};       // (rows + 1) x (columns + 1), at the corners; or none
};

struct Tile
{
    Areas areas{};
    std::vector<Heights> heights; // a chunk each, by row then column; none: a tile without ground
    std::array<std::uint16_t, chunk_count> holes{};
    std::vector<WaterPiece> water; // by chunk
};

// A tile as the file has it.
struct Encoded
{
    std::map<Section, std::vector<std::uint8_t>> sections;
    std::set<std::uint16_t> areas; // those it names
};
[[nodiscard]] Encoded encode(Tile const& tile); // slow: one thread each

class TerrainFile
{
public:
    // `zone`: the one all of the map is in, 0: its areas tell.
    TerrainFile(link::Expansion expansion, std::uint32_t map, std::uint32_t zone = 0, bool one_building = false)
        : m_expansion{expansion}, m_map{map}, m_zone{zone}, m_one_building{one_building}
    {
    }

    void tile(std::uint32_t row, std::uint32_t column, Encoded tile);
    // The boxes its buildings are in: each goes to every tile there is under it.
    void buildings(std::span<const Box> boxes);
    // A section as it is; it replaces the tile's of the same kind.
    void section(std::uint32_t row, std::uint32_t column, Section kind, std::vector<std::uint8_t> bytes);

    // `zones`: the zone each area is in. One it does not have is its own.
    [[nodiscard]] std::vector<std::uint8_t> bytes(std::map<std::uint16_t, std::uint16_t> const& zones = {}) const;

private:
    link::Expansion m_expansion;
    std::uint32_t m_map;
    std::uint32_t m_zone;
    bool m_one_building;
    std::set<std::uint16_t> m_areas;
    std::map<std::uint32_t, std::map<Section, std::vector<std::uint8_t>>> m_tiles; // by row * 64 + column
};

} // namespace cm::terrain
