// SPDX-License-Identifier: MIT
#include "terrain/Terrain.h"

#include <cm/paths/Paths.h>

#include <zlib.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <format>
#include <utility>

namespace cm::terrain
{

namespace
{

using View = std::span<const std::uint8_t>;

// Terrain::check() saw that what is asked is there; 0 all the same if it is not.
template <class T>
T number_at(View bytes, std::size_t at) noexcept
{
    T value = 0;
    if (at <= bytes.size() && bytes.size() - at >= sizeof(T))
        for (std::size_t b = 0; b < sizeof(T); ++b)
            value = static_cast<T>(value | static_cast<T>(T{bytes[at + b]} << (8 * b)));
    return value;
}
std::uint32_t u32_at(View bytes, std::size_t at) noexcept { return number_at<std::uint32_t>(bytes, at); }
std::uint16_t u16_at(View bytes, std::size_t at) noexcept { return number_at<std::uint16_t>(bytes, at); }
std::uint8_t u8_at(View bytes, std::size_t at) noexcept { return number_at<std::uint8_t>(bytes, at); }
float f32_at(View bytes, std::size_t at) noexcept { return std::bit_cast<float>(u32_at(bytes, at)); }

View section_of(View tile, Section kind) noexcept
{
    auto const sections = std::min(u32_at(tile, 0), max_sections);
    for (std::uint32_t s = 0; s < sections; ++s)
    {
        auto const head = 8 + s * section_head;
        if (u32_at(tile, head) != static_cast<std::uint32_t>(kind))
            continue;
        auto const at = std::min<std::size_t>(u32_at(tile, head + 4), tile.size());
        return tile.subspan(at, std::min<std::size_t>(u32_at(tile, head + 8), tile.size() - at));
    }
    return {};
}

// The ground of a chunk on one of its squares, `down` and `right` from its first corner, from 0 to 1.
double ground_on(View ground, std::uint32_t chunk_of_tile, std::size_t row, std::size_t column, double down, double right) noexcept
{
    auto const chunk = std::size_t{chunk_of_tile} * 8;
    auto const lowest = static_cast<double>(f32_at(ground, chunk));
    auto const where = u32_at(ground, chunk + 4);
    if (where == 0)
        return lowest;
    std::size_t const size = where % 4;
    std::size_t const values = where - size + 4;
    auto const step = static_cast<double>(f32_at(ground, where - size));
    auto const height = [&](std::size_t i) {
        auto const value = size == 1 ? u8_at(ground, values + i) : u16_at(ground, values + i * 2);
        return step * value;
    };
    auto const corner = row * heights_row + column;
    auto const centre = height(corner + 9);
    // On the triangle of the centre and of the nearest side: along it, then towards the centre.
    auto const on = [&](std::size_t from, std::size_t to, double along, double inside) {
        auto const a = height(from);
        auto const b = height(to);
        return lowest + a + (b - a) * along + (centre - (a + b) / 2) * 2 * inside;
    };
    if (down <= right)
        return down <= 1 - right ? on(corner, corner + 1, right, down) : on(corner + 1, corner + heights_row + 1, down, 1 - right);
    return down <= 1 - right ? on(corner, corner + heights_row, down, right)
                             : on(corner + heights_row, corner + heights_row + 1, right, 1 - down);
}
// None without the section.
std::optional<double> ground_at(View ground, Spot const& spot) noexcept
{
    if (ground.empty())
        return std::nullopt;
    auto const row = static_cast<std::size_t>(spot.row);
    auto const column = static_cast<std::size_t>(spot.column);
    return ground_on(ground, chunk_in_tile(spot.chunk), row, column, spot.row - static_cast<double>(row), spot.column - static_cast<double>(column));
}

bool hole_in(View holes, std::uint32_t chunk_of_tile, std::size_t row, std::size_t column) noexcept
{
    auto const bits = u16_at(holes, std::size_t{chunk_of_tile} * 2);
    return (bits >> (row / 2 * 4 + column / 2) & 1) != 0;
}
bool hole_at(View holes, Spot const& spot) noexcept
{
    return hole_in(holes, chunk_in_tile(spot.chunk), static_cast<std::size_t>(spot.row), static_cast<std::size_t>(spot.column));
}

struct Piece
{
    std::uint8_t chunk;
    std::uint8_t kind;
    std::uint8_t row;
    std::uint8_t column;
    std::uint8_t rows;
    std::uint8_t columns;
    std::uint16_t type;
    float level;
    std::uint32_t where;
    std::uint64_t squares;
};
Piece piece_at(View water, std::size_t piece) noexcept
{
    auto const at = water_head + piece * water_size;
    return {u8_at(water, at),     u8_at(water, at + 1),  u8_at(water, at + 2),  u8_at(water, at + 3),   u8_at(water, at + 4),
            u8_at(water, at + 5), u16_at(water, at + 6), f32_at(water, at + 8), u32_at(water, at + 12), number_at<std::uint64_t>(water, at + 16)};
}

// The surface of a piece at a spot of its chunk; none where it has none.
std::optional<double> level_at(View water, Piece const& piece, Spot const& spot) noexcept
{
    auto const row = static_cast<unsigned>(spot.row);
    auto const column = static_cast<unsigned>(spot.column);
    if (row < piece.row || row - piece.row >= piece.rows || column < piece.column || column - piece.column >= piece.columns)
        return std::nullopt;
    auto const square = (row - piece.row) * piece.columns + column - piece.column;
    if (square >= 64 || (piece.squares >> square & 1) == 0)
        return std::nullopt;
    if (piece.where == 0)
        return static_cast<double>(piece.level);
    auto const side = piece.columns + 1U;
    auto const corner = (row - piece.row) * side + column - piece.column;
    auto const level = [&](unsigned i) { return static_cast<double>(f32_at(water, piece.where + std::size_t{i} * 4)); };
    auto const down = spot.row - row;
    auto const right = spot.column - column;
    auto const above = level(corner) + (level(corner + 1) - level(corner)) * right;
    auto const below = level(corner + side) + (level(corner + side + 1) - level(corner + side)) * right;
    return above + (below - above) * down;
}

// A foot is this near what it stands on, over or under it.
constexpr double near_enough = 0.1;

} // namespace

cm::expected<Terrain, std::string> Terrain::open(std::filesystem::path const& path, link::Expansion expansion, std::uint32_t map)
{
    auto const fail = [&](std::string const& what) { return cm::unexpected(cm::paths::to_utf8(path) + ": " + what); };
    auto file = Mapping::open(path);
    if (!file)
        return fail(file.error());
    Terrain out;
    out.m_file = std::move(*file);
    out.m_bytes = out.m_file.bytes();
    if (auto const good = out.check(expansion, map); !good)
        return fail(good.error());
    return out;
}

cm::expected<Terrain, std::string> Terrain::parse(std::vector<std::uint8_t> bytes, link::Expansion expansion, std::uint32_t map)
{
    Terrain out;
    out.m_memory = std::move(bytes);
    out.m_bytes = out.m_memory;
    if (auto const good = out.check(expansion, map); !good)
        return cm::unexpected(good.error());
    return out;
}

namespace
{

bool good_ground(View section) noexcept
{
    if (section.size() < chunk_count * 8)
        return false;
    for (std::size_t c = 0; c < chunk_count; ++c)
    {
        if (!std::isfinite(f32_at(section, c * 8)))
            return false;
        auto const where = std::size_t{u32_at(section, c * 8 + 4)};
        if (where == 0)
            continue;
        auto const size = where % 4;
        if ((size != 1 && size != 2) || where - size + 4 + size * height_count > section.size() || !std::isfinite(f32_at(section, where - size)))
            return false;
    }
    return true;
}

bool good_water(View section) noexcept
{
    std::size_t const pieces = u32_at(section, 0);
    if (section.size() < water_head || pieces > (section.size() - water_head) / water_size)
        return false;
    std::uint8_t last = 0;
    for (std::size_t p = 0; p < pieces; ++p)
    {
        auto const piece = piece_at(section, p);
        if (piece.chunk < last || piece.kind > std::to_underlying(Liquid::slime) || piece.rows == 0 || piece.columns == 0 ||
            piece.row + piece.rows > squares_side || piece.column + piece.columns > squares_side || !std::isfinite(piece.level))
            return false;
        last = piece.chunk;
        if (piece.where == 0)
            continue;
        auto const corners = (piece.rows + std::size_t{1}) * (piece.columns + std::size_t{1});
        if (piece.where + corners * 4 > section.size())
            return false;
        for (std::size_t i = 0; i < corners; ++i)
            if (!std::isfinite(f32_at(section, piece.where + i * 4)))
                return false;
    }
    return true;
}

bool good_buildings(View section) noexcept
{
    if (section.size() % building_size != 0)
        return false;
    for (std::size_t at = 0; at < section.size(); at += 4)
        if (!std::isfinite(f32_at(section, at)))
            return false;
    return true;
}

bool good_section(std::uint32_t kind, View section) noexcept
{
    switch (static_cast<Section>(kind))
    {
    case Section::area: return section.size() == 2 || section.size() == chunk_count * 2;
    case Section::ground: return good_ground(section);
    case Section::water: return good_water(section);
    case Section::holes: return section.size() == chunk_count * 2;
    case Section::buildings: return good_buildings(section);
    }
    return true; // of a later program
}

} // namespace

cm::expected<void, std::string> Terrain::check(link::Expansion expansion, std::uint32_t map)
{
    auto const fail = [](std::string what) { return cm::unexpected(std::move(what)); };
    if (m_bytes.size() < 8)
        return fail(std::format("truncated ({} bytes)", m_bytes.size()));
    if (u32_at(m_bytes, 0) != file_magic)
        return fail("not a terrain file");
    if (auto const format = u32_at(m_bytes, 4); format != file_format)
        return fail(std::format("format {}, this program reads {}: extract the client's data again (cm_extract --only terrain)", format, file_format));
    if (m_bytes.size() < header_size + index_size)
        return fail(std::format("truncated ({} bytes)", m_bytes.size()));
    if (auto const of = u32_at(m_bytes, 8); of != static_cast<std::uint32_t>(expansion))
        return fail(std::format("of another version ({}, not {})", of <= 2 ? link::to_string(static_cast<link::Expansion>(of)) : "unknown",
                                link::to_string(expansion)));
    if (auto const of = u32_at(m_bytes, 12); of != map)
        return fail(std::format("of the map {}, not {}", of, map));
    if (auto const size = number_at<std::uint64_t>(m_bytes, 16); size != m_bytes.size())
        return fail(std::format("{} bytes, its header says {}", m_bytes.size(), size));
    auto const rest = m_bytes.subspan(header_size);
    if (crc32_z(0, rest.data(), rest.size()) != u32_at(m_bytes, 24))
        return fail("damaged (its checksum is wrong)");

    // Written by us, so all this holds; a file made by hand is refused all the same.
    std::uint64_t const areas = u32_at(m_bytes, 36);
    auto const tiles_from = header_size + index_size + areas * 4;
    if (areas > 0xFFFF || tiles_from > m_bytes.size())
        return fail("damaged (its areas)");
    for (std::size_t a = 1; a < areas; ++a)
        if (u16_at(m_bytes, header_size + index_size + a * 4) <= u16_at(m_bytes, header_size + index_size + a * 4 - 4))
            return fail("damaged (its areas)");
    for (std::size_t t = 0; t < tile_count; ++t)
    {
        auto const start = std::uint64_t{u32_at(m_bytes, header_size + t * 4)} * 8;
        if (start == 0)
            continue;
        auto const bad = [&] { return fail(std::format("damaged (its tile {})", t)); };
        if (start < tiles_from || start + 8 > m_bytes.size())
            return bad();
        auto const tile = m_bytes.subspan(static_cast<std::size_t>(start));
        auto const sections = u32_at(tile, 0);
        if (sections > max_sections || 8 + sections * section_head > tile.size())
            return bad();
        for (std::uint32_t s = 0; s < sections; ++s)
        {
            auto const head = 8 + s * section_head;
            std::size_t const at = u32_at(tile, head + 4);
            std::size_t const size = u32_at(tile, head + 8);
            if (at % 8 != 0 || at > tile.size() || size > tile.size() - at || !good_section(u32_at(tile, head), tile.subspan(at, size)))
                return bad();
        }
        ++m_tiles;
    }
    return {};
}

View Terrain::tile_of(Chunk chunk) const noexcept
{
    if (chunk >= world_chunks * world_chunks)
        return {};
    auto const tile = std::size_t{tile_row(chunk)} * tiles_side + tile_column(chunk);
    auto const start = std::size_t{u32_at(m_bytes, header_size + tile * 4)} * 8;
    return start == 0 || start > m_bytes.size() ? View{} : m_bytes.subspan(start);
}

bool Terrain::has_tile(Chunk chunk) const noexcept
{
    return !tile_of(chunk).empty();
}

bool Terrain::one_building() const noexcept
{
    return (u32_at(m_bytes, 28) & flag_one_building) != 0;
}

std::uint32_t Terrain::area(Chunk chunk) const noexcept
{
    auto const areas = section_of(tile_of(chunk), Section::area);
    return u16_at(areas, areas.size() == 2 ? 0 : std::size_t{chunk_in_tile(chunk)} * 2);
}

std::uint32_t Terrain::zone_of(std::uint32_t area) const noexcept
{
    std::size_t from = 0;
    std::size_t to = u32_at(m_bytes, 36);
    while (from < to)
    {
        auto const middle = from + (to - from) / 2;
        auto const at = header_size + index_size + middle * 4;
        auto const found = u16_at(m_bytes, at);
        if (found == area)
            return u16_at(m_bytes, at + 2);
        if (found < area)
            from = middle + 1;
        else
            to = middle;
    }
    return area;
}

Place Terrain::at(float x, float y, float z) const noexcept
{
    Place out;
    out.zone = out.area = u32_at(m_bytes, 32);
    out.building = one_building() && !m_scenery;
    auto const spot = spot_of(x, y);
    if (!spot || !std::isfinite(z))
        return out;
    auto const tile = tile_of(spot->chunk); // empty: none, or the map is one building
    if (auto const area = this->area(spot->chunk); area != 0)
    {
        out.area = area;
        out.zone = zone_of(area);
    }

    // The ground.
    auto const point = static_cast<double>(z);
    auto const ground = ground_at(section_of(tile, Section::ground), *spot);
    bool const hole = ground && hole_at(section_of(tile, Section::holes), *spot);
    if (ground)
    {
        out.ground = hole ? Ground::hole : Ground::known;
        out.height = hole ? 0 : static_cast<float>(*ground);
    }
    // What the point stands on, in its double: the ground of the terrain or a floor.
    auto floor = ground && !hole ? ground : std::nullopt;
    if (m_scenery)
        under(Vec{static_cast<double>(x), static_cast<double>(y), point}, floor, out);
    else
    {
        // So near over the ground, a floor between them would be as near.
        bool const on_it = floor && point >= *floor - near_enough && point <= *floor + near_enough;
        auto const buildings = section_of(tile, Section::buildings);
        for (std::size_t at = 0; at + building_size <= buildings.size(); at += building_size)
        {
            auto const edge = [&](std::size_t i) { return f32_at(buildings, at + i * 4); };
            if (x < edge(0) || y < edge(1) || x > edge(3) || y > edge(4) || z < edge(2))
                continue; // not over it
            out.building = out.building || z <= edge(5);
            // All of it under the ground, for who is above: not between them.
            if (out.ground == Ground::known && !on_it && (point < *ground || static_cast<double>(edge(5)) > *ground))
                out.ground = Ground::building;
        }
    }

    // The water: that of a building first. As the client has it, not under the ground, and in it up to a hundredth of a yard above.
    constexpr double margin = 0.01;
    auto const water_of = [&](Liquid kind, std::uint16_t type, double level) {
        return Water{.kind = kind,
            .type = type,
            .level = static_cast<float>(level),
            .above = static_cast<float>(level - point),
            .depth = floor ? std::optional{static_cast<float>(level - *floor)} : std::nullopt};
    };
    if (m_scenery)
        if (auto const pool = m_scenery->pool(Vec{static_cast<double>(x), static_cast<double>(y), point}); pool && (!floor || pool->level > *floor))
        {
            out.water = water_of(pool->kind, pool->type, pool->level);
            if (point < pool->level + margin)
                return out;
        }
    if (ground && !hole && point < *ground - margin)
        return out;
    auto const water = section_of(tile, Section::water);
    if (water.empty())
        return out;
    auto const chunk = chunk_in_tile(spot->chunk);
    std::size_t from = 0; // the first piece of the chunk
    for (std::size_t to = u32_at(water, 0); from < to;)
    {
        auto const middle = from + (to - from) / 2;
        if (u8_at(water, water_head + middle * water_size) < chunk)
            from = middle + 1;
        else
            to = middle;
    }
    for (std::size_t const end = u32_at(water, 0); from < end; ++from)
    {
        auto const piece = piece_at(water, from);
        if (piece.chunk != chunk)
            break;
        auto const level = level_at(water, piece, *spot);
        if (!level || (floor && *level <= *floor))
            continue;
        bool const in_it = point < *level + margin;
        if (!in_it && out.water && static_cast<double>(out.water->level) >= *level)
            continue;
        out.water = water_of(static_cast<Liquid>(piece.kind), piece.type, *level);
        if (in_it)
            break;
    }
    return out;
}

// The first floor under a point, if it is over the ground of the terrain (`floor`), and the room it is in.
void Terrain::under(Vec const& point, std::optional<double>& floor, Place& out) const noexcept
{
    auto const below = m_scenery->below(point + Vec{0, 0, near_enough});
    // Over the ground, or under all of it: the ground of the terrain is not what one stands on.
    auto const first = [&](double height) { return !floor || height > *floor || *floor > point.z + near_enough; };
    if (below.room && first(below.room->height))
    {
        out.building = true;
        out.room = below.room->flags;
        if (below.room->area != 0)
        {
            out.area = below.room->area;
            out.zone = below.room->zone;
        }
    }
    if (below.unsure && !(floor && std::abs(point.z - *floor) <= near_enough))
    {
        out.building = true;
        if (out.ground == Ground::known)
            out.ground = Ground::building;
        return;
    }
    if (!below.height || !first(*below.height))
        return;
    floor = below.height;
    out.ground = Ground::known;
    out.height = static_cast<float>(*below.height);
}

bool Terrain::sees(Vec const& from, Vec const& to) const noexcept
{
    constexpr double the_end = 1e6;
    auto const somewhere = [](Vec const& at) { return std::abs(at.x) < the_end && std::abs(at.y) < the_end && std::abs(at.z) < the_end; }; // a NaN is not
    if (!somewhere(from) || !somewhere(to))
        return true;
    return !(m_scenery && m_scenery->hides(from, to)) && !ground_hides(from, to);
}

// A segment goes from square to square; on each of the four triangles of one, its height over the ground is a straight line: it is enough to
// look where it comes in, where it goes from one to another, and where it goes out. It passes through the ground where it was over it and is
// under it, or the other way round; a hole lets it through.
bool Terrain::ground_hides(Vec const& from, Vec const& to) const noexcept
{
    constexpr double square = 1600.0 / 3.0 / chunks_side / squares_side;
    constexpr double corner = 32 * 1600.0 / 3.0;
    constexpr auto side = static_cast<double>(world_chunks * squares_side);
    std::array const start{(corner - from.x) / square, (corner - from.y) / square}; // down the rows, along the columns
    std::array const way{(from.x - to.x) / square, (from.y - to.y) / square};
    // What of it is on the grid.
    double t = 0;
    double last = 1;
    for (std::size_t i = 0; i < 2; ++i)
    {
        if (way[i] == 0)
        {
            if (!(start[i] >= 0 && start[i] < side))
                return false;
            continue;
        }
        auto const a = -start[i] / way[i];
        auto const b = (side - start[i]) / way[i];
        t = std::max(t, std::min(a, b));
        last = std::min(last, std::max(a, b));
    }
    if (!(t <= last))
        return false;
    std::array<std::uint32_t, 2> at{};
    for (std::size_t i = 0; i < 2; ++i)
        at[i] = static_cast<std::uint32_t>(std::clamp(std::floor(start[i] + way[i] * t), 0.0, side - 1));
    Chunk chunk = 0;
    bool first = true;
    View ground;
    View holes;
    int over = 0; // 1: it was over the ground; -1: under it; 0: there was none
    for (;;)
    {
        auto const here = at[0] / squares_side * world_chunks + at[1] / squares_side;
        if (first || here != chunk)
        {
            if (first || tile_row(here) != tile_row(chunk) || tile_column(here) != tile_column(chunk))
            {
                auto const tile = tile_of(here);
                ground = section_of(tile, Section::ground);
                holes = section_of(tile, Section::holes);
            }
            chunk = here;
            first = false;
        }
        // Where it leaves this square, and by which side.
        double out = last;
        std::size_t by = 2;
        for (std::size_t i = 0; i < 2; ++i)
            if (way[i] != 0)
                if (auto const side_at = (static_cast<double>(at[i]) + (way[i] > 0 ? 1 : 0) - start[i]) / way[i]; side_at < out)
                {
                    out = side_at;
                    by = i;
                }
        auto const row = at[0] % squares_side;
        auto const column = at[1] % squares_side;
        if (ground.empty() || (!holes.empty() && hole_in(holes, chunk_in_tile(chunk), row, column)))
            over = 0;
        else
        {
            std::array<double, 4> when{t, out, out, out};
            // Its diagonals.
            auto const down = start[0] - static_cast<double>(at[0]);
            auto const right = start[1] - static_cast<double>(at[1]);
            if (way[0] != way[1])
                when[1] = std::clamp((right - down) / (way[0] - way[1]), t, std::max(t, out));
            if (way[0] != -way[1])
                when[2] = std::clamp((1 - right - down) / (way[0] + way[1]), t, std::max(t, out));
            for (auto const one : when)
            {
                auto const height = ground_on(ground, chunk_in_tile(chunk), row, column, std::clamp(down + way[0] * one, 0.0, 1.0),
                    std::clamp(right + way[1] * one, 0.0, 1.0));
                auto const now = from.z + (to.z - from.z) * one >= height ? 1 : -1;
                if (over != 0 && now != over)
                    return true;
                over = now;
            }
        }
        if (by == 2)
            return false;
        t = std::max(t, out);
        if (way[by] > 0 ? ++at[by] >= world_chunks * squares_side : at[by]-- == 0)
            return false;
    }
}

} // namespace cm::terrain
