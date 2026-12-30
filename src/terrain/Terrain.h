// SPDX-License-Identifier: MIT
// The terrain of one map (Format.h), and the one question it answers: what is at this point?
//
//     auto const terrain = terrain::Terrain::open(path, link::Expansion::wotlk, 571);
//     auto const at = terrain->at(x, y, z);
//     if (at.ground == terrain::Ground::known && z < at.height - 1) ...   // under the ground
//     if (at.water && at.water->above > 1.5F) ...                         // swims
//
// The file is seen in memory, not read (Mapping.h): the processes of a machine share it, and nothing is ever loaded or freed
// while people play. A cut or damaged one is refused (its CRC), and every start and size in it is checked then. Const: any
// thread.
//
// What the terrain is not: the buildings (bridges, houses, caves, cities) and the objects on it. Where a building may be
// between the ground and the point, the answer is Ground::building, not a height that could be wrong; its own water and areas
// (the canals of Stormwind, the inside of Ironforge) are not known either, and `building` says so. An object that is not a
// building (a rock, a crate, a small bridge) is not seen at all.
#pragma once

#include "terrain/Format.h"
#include "terrain/Mapping.h"

#include <cm/bytes/Expected.h>
#include <cm/link/Expansion.h>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace cm::terrain
{

enum class Ground : std::uint8_t
{
    none,     // no terrain there: out of the map, or the whole map is one building
    known,    // at `height`; above the point when the point is under the ground
    building, // unknown: a floor may be between. `height` is that of the terrain
    hole,     // the terrain is open there, for the way into a cave or a cellar
};

struct Water
{
    Liquid kind = Liquid::water;
    std::uint16_t type = 0;     // LiquidType's number
    float level = 0;            // its surface
    float above = 0;            // from the point up to the surface; less than 0: the point is out of the water, over it
    std::optional<float> depth; // from the ground of the terrain up to the surface; none over a hole
};

struct Place
{
    Ground ground = Ground::none;
    float height = 0;            // with known and building only
    bool building = false;       // the point is in the box of a building: it may have other water and be in another area
    std::optional<Water> water;  // the one the point is in, else the highest under it
    std::uint32_t zone = 0;      // AreaTable's numbers; 0: none
    std::uint32_t area = 0;      // the smallest: the zone itself where it has no part
    // The part of the zone; 0 where there is none.
    [[nodiscard]] std::uint32_t subzone() const noexcept { return area == zone ? 0 : area; }
};

class Terrain
{
public:
    // Fails, with the path and the reason, when the file is missing, damaged, or not of this version, map or format. It is
    // read once, whole, to be checked: 50 MB at most.
    static cm::expected<Terrain, std::string> open(std::filesystem::path const& path, link::Expansion expansion, std::uint32_t map);
    // The same on bytes already in memory.
    static cm::expected<Terrain, std::string> parse(std::vector<std::uint8_t> bytes, link::Expansion expansion, std::uint32_t map);

    [[nodiscard]] Place at(float x, float y, float z) const noexcept;

    // AreaTable's number at a chunk; 0: none (no tile there, no area on it).
    [[nodiscard]] std::uint32_t area(Chunk chunk) const noexcept;
    [[nodiscard]] std::uint32_t area(float x, float y) const noexcept
    {
        auto const chunk = chunk_of(x, y);
        return chunk ? area(*chunk) : 0;
    }
    [[nodiscard]] bool has_tile(Chunk chunk) const noexcept;
    [[nodiscard]] bool one_building() const noexcept;
    [[nodiscard]] std::size_t tiles() const noexcept { return m_tiles; }
    [[nodiscard]] std::size_t size() const noexcept { return m_bytes.size(); }

private:
    using View = std::span<const std::uint8_t>;

    Terrain() = default;
    cm::expected<void, std::string> check(link::Expansion expansion, std::uint32_t map);
    [[nodiscard]] View tile_of(Chunk chunk) const noexcept; // empty: none
    [[nodiscard]] std::uint32_t zone_of(std::uint32_t area) const noexcept;

    Mapping m_file;
    std::vector<std::uint8_t> m_memory; // of parse()
    View m_bytes;                       // of one or the other: neither moves
    std::size_t m_tiles = 0;
};

} // namespace cm::terrain
