// SPDX-License-Identifier: MIT
// What cm_extract reads in the client's files of the world, bounded: the tiles a map has (WDT); of a tile (ADT), its
// ground, its areas, its water and what stands on it. The three versions have the same files, but for the water: that
// of 3.3.5a is in a table of the tile (MH2O), or as before in each chunk (MCLQ), or both.
#pragma once

#include "terrain/TerrainFile.h"

#include <cm/bytes/Expected.h>
#include <cm/link/Expansion.h>

#include <array>
#include <bitset>
#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <vector>

namespace cm::extract
{

// A building (WMO) or an object (M2) that stands there.
struct Placed
{
    std::string model; // as the client names it
    bool building = false;
    std::array<float, 3> where{};
    std::array<float, 3> degrees{}; // turned_by() of ModelFiles.h
    float scale = 1;
    terrain::Box box; // of a building, as the file says it
    std::uint32_t set = 0; // which of its sets of objects
    std::uint32_t name_set = 0; // of WMOAreaTable

    [[nodiscard]] friend auto operator<=>(Placed const&, Placed const&) = default;
};

struct MapTiles
{
    bool one_building = false;              // no terrain: the map is one building (a dungeon)
    std::bitset<terrain::tile_count> tiles; // row * 64 + column (terrain/Format.h)
    std::vector<Placed> placed;             // that building
};
[[nodiscard]] cm::expected<MapTiles, std::string> read_wdt(std::span<const std::uint8_t> bytes);

// What each LiquidType is; 1.12.1 and 2.4.3 do not need it.
using LiquidKinds = std::map<std::uint32_t, terrain::Liquid>;

struct AdtTile
{
    // As the file says it: a few of the client's own say one that is not in AreaTable (Expansion01_59_36, at the edge of
    // Outland: 1176461312).
    std::array<std::uint32_t, terrain::chunk_count> areas{};
    terrain::Tile tile; // all but its areas
    std::vector<Placed> placed;
};
[[nodiscard]] cm::expected<AdtTile, std::string> read_adt(std::span<const std::uint8_t> bytes, link::Expansion version, std::uint32_t map,
                                                          LiquidKinds const& kinds);

} // namespace cm::extract
