// SPDX-License-Identifier: MIT
// The models of the scenery of a version of the game, all in one file: <client data>/<version>/terrain/models.cmm, written by cm_extract
// (SceneryFile.h), seen in memory by the servers. A model is there once, however many times it stands in the world (Scenery.h): what stops
// a body of a building (WMO) or of an object (M2), the water of a building, its groups (its rooms). Nothing of what is only seen.
//
//   header    u32 magic, format, expansion; u32 the CRC-32 (zlib's) of all that follows the header; u64 the file's size; u32 how many
//             models, u32 zero
//   index     for each model, u64 where it starts, u64 its size in bytes; a multiple of 8
//   models    u32 kind (1: a building); u32 how many groups, nodes, triangles, vertices; u32 zero; the frame of its tree; then
//             nodes      its tree (Tree.h), of its triangles
//             vertices   3 x f32 each, those of a group together
//             triangles  3 x u16, its vertices, from the first of its group; u16 its group, and with the bit 15, one can see through it;
//                        with the bit 14, a wall the client never draws: a body stops there, and never stands on it
//             groups     u32 the first of its vertices; u32 the client's flags; 6 x f32 its box; u32 where its water is, from the start
//                        of the model, a multiple of 4; 0: it has none
//             waters     u8 kind (Liquid), u8 1: all the group is in it, u16 LiquidType's number, u16 columns, u16 rows (of squares),
//                        f32 x and y of its first corner, f32 level; without the 1: (columns + 1) x (rows + 1) x f32, the levels at the
//                        corners, by rows, x along the columns; then a bit for each square that has it, from the lowest, by rows
#pragma once

#include "terrain/Mapping.h"
#include "terrain/Tree.h"

#include <cm/bytes/Expected.h>
#include <cm/link/Expansion.h>

#include <filesystem>
#include <optional>
#include <string>

namespace cm::terrain
{

inline constexpr std::uint32_t models_magic = 0x314D4D43; // "CMM1"
inline constexpr std::uint32_t models_format = 2;
inline constexpr std::string_view models_file = "models.cmm";
inline constexpr std::size_t models_header = 32;
inline constexpr std::size_t model_header = 24 + frame_size;
inline constexpr std::size_t vertex_size = 12;
inline constexpr std::size_t triangle_size = 8;
inline constexpr std::size_t group_size = 36;
inline constexpr std::size_t pool_size = 20;
inline constexpr std::uint16_t see_through = 0x8000;
inline constexpr std::uint16_t never_drawn = 0x4000;
inline constexpr std::uint16_t group_bits = 0x3FFF;
inline constexpr std::uint32_t max_groups = group_bits; // the client's have less than 1000

// Water of a building, on squares of its own.
inline constexpr double pool_square = 100.0 / 24; // yards

// A place where a segment meets a model: how far along it, from 0 to 1, and in which of its groups.
struct Touch
{
    double at = 0;
    std::uint32_t group = 0;
};

class Model
{
public:
    explicit Model(std::uint8_t const* at) noexcept : m_at{at} {}
    [[nodiscard]] bool building() const noexcept { return word(0) != 0; }
    [[nodiscard]] std::uint32_t groups() const noexcept { return word(1); }
    [[nodiscard]] std::uint32_t triangles() const noexcept { return word(3); }

    enum class What : std::uint8_t
    {
        floors, // what faces up along the segment: a body coming down it stands there
        walls,  // what one cannot see through, from either side
        all,    // all it is made of, from either side
    };
    // The first it meets before `until`; `any`: whichever it finds first.
    [[nodiscard]] std::optional<Touch> meets(Vec const& from, Vec const& along, double until, What what, bool any) const noexcept;

    struct Pool
    {
        Liquid kind = Liquid::water;
        std::uint16_t type = 0;
        double level = 0;
    };
    // Its water over or under a point, that of the group whose box the point is in: the one it is in, else the highest under it.
    [[nodiscard]] std::optional<Pool> pool(Vec const& point) const noexcept;

    [[nodiscard]] std::uint8_t const* group_at(std::uint32_t group) const noexcept { return groups_at() + std::size_t{group} * group_size; }

private:
    [[nodiscard]] std::uint32_t word(std::size_t i) const noexcept { return load<std::uint32_t>(m_at + i * 4); }
    [[nodiscard]] std::uint8_t const* nodes_at() const noexcept { return m_at + model_header; }
    [[nodiscard]] std::uint8_t const* vertices_at() const noexcept { return nodes_at() + std::size_t{word(2)} * node_size; }
    [[nodiscard]] std::uint8_t const* triangles_at() const noexcept { return vertices_at() + std::size_t{word(4)} * vertex_size; }
    [[nodiscard]] std::uint8_t const* groups_at() const noexcept { return triangles_at() + std::size_t{word(3)} * triangle_size; }

    std::uint8_t const* m_at;
};

// Of a file of models: `count` of them, told of by an index that begins at `index`, each from `first` on and whole. The first that is not;
// `count`: all are. The index itself is there.
[[nodiscard]] std::uint32_t first_bad_model(std::span<const std::uint8_t> file, std::size_t index, std::uint32_t count, std::uint64_t first) noexcept;

class Models
{
public:
    // Fails, with the path and the reason, when the file is missing, damaged, or not of this version or format. It is read once, whole, to
    // be checked: all that a question asks of it is then known to be there.
    static cm::expected<Models, std::string> open(std::filesystem::path const& path, link::Expansion expansion);
    static cm::expected<Models, std::string> parse(std::vector<std::uint8_t> bytes, link::Expansion expansion);

    [[nodiscard]] std::uint32_t count() const noexcept { return load<std::uint32_t>(m_bytes.data() + 24); }
    [[nodiscard]] Model model(std::uint32_t which) const noexcept
    {
        return Model{m_bytes.data() + load<std::uint64_t>(m_bytes.data() + models_header + std::size_t{which} * 16)};
    }
    // What the files of the maps made with it say of it.
    [[nodiscard]] std::uint32_t print() const noexcept { return load<std::uint32_t>(m_bytes.data() + 12); }
    [[nodiscard]] std::size_t size() const noexcept { return m_bytes.size(); }

private:
    Models() = default;
    [[nodiscard]] cm::expected<void, std::string> check(link::Expansion expansion) const;

    Mapping m_file;
    std::vector<std::uint8_t> m_memory; // of parse()
    std::span<const std::uint8_t> m_bytes;
};

} // namespace cm::terrain
