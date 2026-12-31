// SPDX-License-Identifier: MIT
// The terrain of one map (Format.h), and the one question it answers: what is at this point?
//
//     auto const terrain = terrain::Terrain::open(path, link::Expansion::wotlk, 571);
//     auto const at = terrain->at(x, y, z);
//     if (at.ground == terrain::Ground::known && z < at.height - 1) ...   // under the ground
//     if (at.water && at.water->above > 1.5F) ...                         // swims
//     if (terrain->sees({x, y, z + 2}, {x2, y2, z2 + 2})) ...             // no wall and no hill between them
//
// The file is seen in memory, not read (Mapping.h): the processes of a machine share it, and nothing is ever loaded or freed
// while people play. A cut or damaged one is refused (its CRC), and every start and size in it is checked then. Const: any
// thread.
//
// With its scenery (Scenery.h), what a point is over may be the floor of a building or an object, and the water and the areas of the buildings
// are known: the canals of Stormwind, the inside of Ironforge. Without it, where a building may be between the ground and the point, the
// answer is Ground::building, not a height that could be wrong; nothing but the ground hides anything, and an object (a rock, a crate, a
// small bridge) is not seen at all. What the server itself puts in the world is not known here: neither a door nor a chest.
#pragma once

#include "terrain/Format.h"
#include "terrain/Mapping.h"
#include "terrain/Scenery.h"

#include <cm/bytes/Expected.h>
#include <cm/link/Expansion.h>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace cm::terrain
{

enum class Ground : std::uint8_t
{
    none,     // nothing under the point: out of the map, or of the building the whole map is
    known,    // at `height`, of the terrain, a building or an object; above the point when the point is under the terrain
    building, // unknown: a floor may be between. `height` is that of the terrain
    hole,     // the terrain is open there, for the way into a cave or a cellar
};

struct Water
{
    Liquid kind = Liquid::water;
    std::uint16_t type = 0;     // LiquidType's number
    float level = 0;            // its surface
    float above = 0;            // from the point up to the surface; less than 0: the point is out of the water, over it
    std::optional<float> depth; // from the ground up to the surface; none when it is not known
};

struct Place
{
    Ground ground = Ground::none;
    float height = 0;            // with known and building only
    bool building = false;       // over a floor of a building; without the scenery, in its box: it may have other water and be in another area
    std::optional<std::uint32_t> room; // with the scenery, over a floor of a building: the client's flags of its group (some are in the open air)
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
    // read once, whole, to be checked: 60 MB at most.
    static cm::expected<Terrain, std::string> open(std::filesystem::path const& path, link::Expansion expansion, std::uint32_t map);
    // The same on bytes already in memory.
    static cm::expected<Terrain, std::string> parse(std::vector<std::uint8_t> bytes, link::Expansion expansion, std::uint32_t map);

    // From then on, it is asked too.
    void set_scenery(Scenery scenery) { m_scenery.emplace(std::move(scenery)); }
    [[nodiscard]] Scenery const* scenery() const noexcept { return m_scenery ? &*m_scenery : nullptr; }

    [[nodiscard]] Place at(float x, float y, float z) const noexcept;

    // Neither the ground nor a building is between these two points. What is under the ground sees what is under it.
    [[nodiscard]] bool sees(Vec const& from, Vec const& to) const noexcept;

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
    void under(Vec const& point, std::optional<double>& floor, Place& out) const noexcept;
    [[nodiscard]] bool ground_hides(Vec const& from, Vec const& to) const noexcept;

    Mapping m_file;
    std::vector<std::uint8_t> m_memory; // of parse()
    View m_bytes;                       // of one or the other: neither moves
    std::size_t m_tiles = 0;
    std::optional<Scenery> m_scenery;
};

} // namespace cm::terrain
