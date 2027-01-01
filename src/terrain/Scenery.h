// SPDX-License-Identifier: MIT
// The scenery of one map: where the buildings and the objects of the client's own files stand (Models.h has what they are), one file per map:
// <client data>/<version>/terrain/<map>.cmp, written by cm_extract with the models. Read only, and the same for everybody: what a server
// puts in the world itself (doors, chests) is not there. Its questions are asked through Terrain.h, that knows the ground too.
//
//   header      u32 magic, format, expansion, map; u64 the file's size; u32 the CRC-32 (zlib's) of all that follows the header; u32 that
//               of the models it was made with; u32 how many nodes, placements, areas; u32 zero; the frame of its tree; 2 x u32 zero
//   nodes       its tree (Tree.h), of its placements
//   placements  3 x f32 where; 4 x f32 how it is turned, a quaternion (x, y, z, w); f32 how many times its size; 6 x f32 the box it is in;
//               u32 its model, 0xFFFFFFFF: one that could not be read; u32 the first of the areas of its groups, 0xFFFFFFFF: they have none
//   areas       {u16 AreaTable's number, u16 the zone it is in, itself for a zone} for each group of a building; 0: that of the ground
#pragma once

#include "terrain/Models.h"

#include <memory>

namespace cm::terrain
{

inline constexpr std::uint32_t scenery_magic = 0x31504D43; // "CMP1"
inline constexpr std::uint32_t scenery_format = 1;
inline constexpr std::size_t scenery_header = 80;
inline constexpr std::size_t placement_size = 64;
inline constexpr std::size_t area_size = 4;
inline constexpr std::uint32_t unknown = 0xFFFFFFFF;

struct RoomArea
{
    std::uint16_t area = 0;
    std::uint16_t zone = 0;
};

struct Placement
{
    std::array<float, 3> where{};
    std::array<float, 4> turned{0, 0, 0, 1};
    float scale = 1;
    Box box;
    std::uint32_t model = unknown;
    std::uint32_t areas = unknown;

    [[nodiscard]] Vec origin() const noexcept { return {static_cast<double>(where[0]), static_cast<double>(where[1]), static_cast<double>(where[2])}; }
};

// Turned as the quaternion says.
[[nodiscard]] inline Vec turn(std::array<double, 4> const& by, Vec const& what) noexcept
{
    Vec const axis{by[0], by[1], by[2]};
    auto const twice = cross(axis, what) * 2;
    return what + twice * by[3] + cross(axis, twice);
}
// A segment from a point of the world, as the model that is placed has it.
struct Segment
{
    Vec from;
    Vec along;
};
[[nodiscard]] Segment as_the_model_has_it(Placement const& placement, Vec const& from, Vec const& along) noexcept;
// First `b`, then `a`.
[[nodiscard]] inline std::array<double, 4> turn_then(std::array<double, 4> const& a, std::array<double, 4> const& b) noexcept
{
    return {a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1], a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
        a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3], a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]};
}

class Scenery
{
public:
    static cm::expected<Scenery, std::string> open(std::filesystem::path const& path, link::Expansion expansion, std::uint32_t map,
        std::shared_ptr<Models const> models);
    static cm::expected<Scenery, std::string> parse(std::vector<std::uint8_t> bytes, link::Expansion expansion, std::uint32_t map,
        std::shared_ptr<Models const> models);

    struct Room
    {
        double height = 0; // of its floor
        std::uint32_t area = 0; // AreaTable's numbers; 0: it has none of its own
        std::uint32_t zone = 0;
        std::uint32_t flags = 0; // the client's, of its group
    };
    struct Below
    {
        std::optional<double> height; // of the first floor, of a building or of an object
        std::optional<Room> room;     // the first of a building
        bool unsure = false;          // there may be one nearer: of a building that could not be read
    };
    // What is under this point, from its very height.
    [[nodiscard]] Below below(Vec const& point) const noexcept;
    // A wall, a floor or a roof of a building is between them. The objects are not looked at: one sees past them.
    [[nodiscard]] bool hides(Vec const& from, Vec const& to) const noexcept;
    // The water of a building the point is in, or over.
    [[nodiscard]] std::optional<Model::Pool> pool(Vec const& point) const noexcept;

    [[nodiscard]] std::uint32_t placements() const noexcept { return load<std::uint32_t>(m_bytes.data() + 36); }
    [[nodiscard]] Placement placement(std::uint32_t which) const noexcept;
    [[nodiscard]] std::size_t size() const noexcept { return m_bytes.size(); }

private:
    Scenery() = default;
    [[nodiscard]] cm::expected<void, std::string> check(link::Expansion expansion, std::uint32_t map) const;
    [[nodiscard]] std::uint8_t const* placements_at() const noexcept;
    template <class Look>
    void each(Vec const& from, Vec const& along, double const& until, Look&& look) const;

    std::shared_ptr<Models const> m_models;
    Mapping m_file;
    std::vector<std::uint8_t> m_memory; // of parse()
    std::span<const std::uint8_t> m_bytes;
};

[[nodiscard]] inline std::string scenery_name(std::uint32_t map)
{
    return std::to_string(map) + ".cmp";
}

} // namespace cm::terrain
