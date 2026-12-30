// SPDX-License-Identifier: MIT
// The terrain of a map, one file per map of the world: <client data>/<version>/terrain/<map>.cmt, written by cm_extract from
// the client's files, read by the servers (Terrain.h). Little-endian; tiles and sections start at a multiple of 8.
//
//   header     u32 magic, format, expansion, map; u64 the file's size; u32 the CRC-32 (zlib's) of all that follows the
//              header; u32 flags (1: the map is one building, without any terrain); u32 the zone all of the map is in, 0: its
//              areas tell; u32 how many areas are in the list; 2 x u32 zero
//   index      64 x 64 x u32, by row then column: where the tile starts, in units of 8 bytes; 0: no such tile
//   areas      {u16 area, u16 the zone it is in, itself for a zone}, by area: all those the tiles name
//   tiles      u32 the number of its sections, u32 zero; then for each {u32 kind, u32 start (from the tile's), u32 size in
//              bytes, u32 zero}; then the sections. What a tile has none of has no section
//   sections   area       one u16 (the whole tile is one area) or 256 x u16, a chunk each, by row then column: AreaTable's
//                         number; 0: none
//              ground     256 x {f32 lowest, u32 where}: 0, all of the chunk is at `lowest`; else from the section's start,
//                         a multiple of 4, plus the size of a value (1 or 2): f32 step, then 145 values, each a height:
//                         lowest + step * value. By rows, as the client has them: 9 corners, 8 centres, 9 corners...
//              water      u32 how many pieces, u32 zero; the pieces, by chunk, then as the client looks at them: {u8 chunk,
//                         u8 kind (Liquid), u8 row, u8 column, u8 rows, u8 columns (of squares), u16 LiquidType's number,
//                         f32 level, u32 where, u64 squares}. `squares`: those that have it, from the lowest bit, by the
//                         rows of the piece. `where`, from the section's start: (rows + 1) x (columns + 1) x f32, the
//                         levels at the corners; 0: all at `level`
//              holes      256 x u16, a bit for each 2 x 2 squares, by row then column: no ground there
//              buildings  6 x f32 each: the least x, y and z of the box a building is in, then the greatest
//              A reader passes over the kinds it does not know: a new one does not change the format's number; a section
//              that changes shape does.
//
// The world's grid, the client's: 64 x 64 tiles of 533.33 yd, each of 16 x 16 chunks of 33.33 yd, each of 8 x 8 squares, from
// the corner of the greatest x and y. A row goes down with x, a column with y (the client's file Map_<column>_<row>.adt). A
// place on the line between two chunks is in the one of the lesser x (or y). A square is four triangles around its centre.
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>

namespace cm::terrain
{

inline constexpr std::uint32_t file_magic = 0x31544D43; // "CMT1"
inline constexpr std::uint32_t file_format = 2;
inline constexpr std::size_t header_size = 48;
inline constexpr std::uint32_t tiles_side = 64;
inline constexpr std::uint32_t chunks_side = 16; // of a tile
inline constexpr std::uint32_t squares_side = 8; // of a chunk
inline constexpr std::size_t tile_count = std::size_t{tiles_side} * tiles_side;
inline constexpr std::size_t chunk_count = std::size_t{chunks_side} * chunks_side;
inline constexpr std::size_t height_count = 9 * 9 + 8 * 8; // of a chunk
inline constexpr std::size_t heights_row = 9 + 8;
inline constexpr std::size_t index_size = tile_count * 4;
inline constexpr std::size_t section_head = 16;
inline constexpr std::uint32_t max_sections = 64;
inline constexpr std::size_t water_head = 8;
inline constexpr std::size_t water_size = 24;
inline constexpr std::size_t building_size = 24;
inline constexpr std::uint32_t flag_one_building = 1;

enum class Section : std::uint32_t
{
    area = 1,
    ground = 2,
    water = 3,
    holes = 4,
    buildings = 5,
};

enum class Liquid : std::uint8_t
{
    water = 0,
    ocean = 1,
    magma = 2,
    slime = 3,
};

// A box, in the world's yards.
struct Box
{
    float min[3] = {};
    float max[3] = {};
    [[nodiscard]] friend auto operator<=>(Box const&, Box const&) = default;
};

// A chunk of the world: row * 1024 + column.
using Chunk = std::uint32_t;
inline constexpr std::uint32_t world_chunks = tiles_side * chunks_side;

[[nodiscard]] constexpr Chunk chunk_at(std::uint32_t tile_row, std::uint32_t tile_column, std::uint32_t row,
                                       std::uint32_t column) noexcept
{
    return (tile_row * chunks_side + row) * world_chunks + tile_column * chunks_side + column;
}
[[nodiscard]] constexpr std::uint32_t tile_row(Chunk chunk) noexcept { return chunk / world_chunks / chunks_side; }
[[nodiscard]] constexpr std::uint32_t tile_column(Chunk chunk) noexcept { return chunk % world_chunks / chunks_side; }
// Its place in its tile, by row then column.
[[nodiscard]] constexpr std::uint32_t chunk_in_tile(Chunk chunk) noexcept
{
    return chunk / world_chunks % chunks_side * chunks_side + chunk % chunks_side;
}

// A place in its chunk: how far down its rows and along its columns, in squares, from 0 to 8 (not included).
struct Spot
{
    Chunk chunk = 0;
    double row = 0;
    double column = 0;
};
// None out of the grid, or for what is not a number.
[[nodiscard]] inline std::optional<Spot> spot_of(float x, float y) noexcept
{
    constexpr double tile_yards = 1600.0 / 3.0;
    constexpr double world_squares = double{world_chunks} * squares_side;
    auto const along = [](float at) { return (32.0 - static_cast<double>(at) / tile_yards) * chunks_side * squares_side; };
    auto const row = along(x);
    auto const column = along(y);
    if (!(row >= 0 && row < world_squares && column >= 0 && column < world_squares)) // a NaN fails
        return std::nullopt;
    auto const down = static_cast<std::uint32_t>(row) / squares_side;
    auto const right = static_cast<std::uint32_t>(column) / squares_side;
    return Spot{down * world_chunks + right, row - down * squares_side, column - right * squares_side};
}
[[nodiscard]] inline std::optional<Chunk> chunk_of(float x, float y) noexcept
{
    auto const spot = spot_of(x, y);
    return spot ? std::optional{spot->chunk} : std::nullopt;
}

[[nodiscard]] inline std::string file_name(std::uint32_t map)
{
    return std::to_string(map) + ".cmt";
}

} // namespace cm::terrain
