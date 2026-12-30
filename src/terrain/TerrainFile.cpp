// SPDX-License-Identifier: MIT
#include "terrain/TerrainFile.h"

#include <zlib.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <utility>

namespace cm::terrain
{

namespace
{

using Bytes = std::vector<std::uint8_t>;

void put(Bytes& out, std::uint64_t value, std::size_t size)
{
    for (std::size_t b = 0; b < size; ++b)
        out.push_back(static_cast<std::uint8_t>(value >> (8 * b)));
}
void put(Bytes& out, float value) { put(out, std::bit_cast<std::uint32_t>(value), 4); }
void set(Bytes& out, std::size_t at, std::uint64_t value, std::size_t size = 4)
{
    for (std::size_t b = 0; b < size; ++b)
        out[at + b] = static_cast<std::uint8_t>(value >> (8 * b));
}
void align(Bytes& out, std::size_t to) { out.resize((out.size() + to - 1) / to * to); }

// Up to this relief, in yards, a height on one byte is within a thousandth of a yard of the client's.
constexpr double small_relief = 0.5;

Bytes ground_of(std::vector<Heights> const& heights)
{
    Bytes out(chunk_count * 8);
    for (std::size_t c = 0; c < chunk_count; ++c)
    {
        auto const& chunk = heights[c];
        auto const [low, high] = std::ranges::minmax(chunk);
        set(out, c * 8, std::bit_cast<std::uint32_t>(low));
        double const relief = static_cast<double>(high) - static_cast<double>(low);
        if (!(relief > 0))
            continue;
        std::size_t const size = relief <= small_relief ? 1 : 2;
        double const most = size == 1 ? 0xFF : 0xFFFF;
        auto const step = static_cast<float>(relief / most);
        set(out, c * 8 + 4, out.size() + size);
        put(out, step);
        for (float const height : chunk)
        {
            auto const steps = step > 0 ? std::round((static_cast<double>(height) - static_cast<double>(low)) / static_cast<double>(step)) : 0.0;
            put(out, static_cast<std::uint64_t>(std::clamp(steps, 0.0, most)), size);
        }
        align(out, 4);
    }
    return out;
}

Bytes water_of(std::vector<WaterPiece> const& pieces)
{
    Bytes out;
    put(out, pieces.size(), 4);
    put(out, 0, 4);
    for (auto const& piece : pieces)
    {
        out.insert(out.end(), {piece.chunk, std::to_underlying(piece.kind), piece.row, piece.column, piece.rows, piece.columns});
        put(out, piece.type, 2);
        put(out, piece.level);
        put(out, 0, 4);
        put(out, piece.squares, 8);
    }
    for (std::size_t p = 0; p < pieces.size(); ++p)
    {
        if (pieces[p].levels.empty())
            continue;
        set(out, water_head + p * water_size + 12, out.size());
        for (float const level : pieces[p].levels)
            put(out, level);
    }
    return out;
}

} // namespace

Encoded encode(Tile const& tile)
{
    Encoded out;
    bool const one = std::ranges::all_of(tile.areas, [&](auto area) { return area == tile.areas.front(); });
    auto& areas = out.sections[Section::area];
    for (auto const area : std::span{tile.areas}.first(one ? 1 : tile.areas.size()))
    {
        put(areas, area, 2);
        if (area != 0)
            out.areas.insert(area);
    }
    if (tile.heights.size() == chunk_count)
        out.sections[Section::ground] = ground_of(tile.heights);
    if (!tile.water.empty())
        out.sections[Section::water] = water_of(tile.water);
    if (std::ranges::any_of(tile.holes, [](auto holes) { return holes != 0; }))
        for (auto const holes : tile.holes)
            put(out.sections[Section::holes], holes, 2);
    return out;
}

void TerrainFile::tile(std::uint32_t row, std::uint32_t column, Encoded tile)
{
    m_areas.merge(tile.areas);
    for (auto& [kind, bytes] : tile.sections)
        section(row, column, kind, std::move(bytes));
}

void TerrainFile::buildings(std::span<const Box> boxes)
{
    std::map<std::uint32_t, Bytes> by_tile;
    std::set<Box> const each{boxes.begin(), boxes.end()};
    for (auto const& box : each)
    {
        // The greatest x is the first row.
        auto const tile_of = [](float at) {
            return static_cast<std::uint32_t>(std::clamp(std::floor(32.0 - static_cast<double>(at) / (1600.0 / 3.0)), 0.0, tiles_side - 1.0));
        };
        for (auto row = tile_of(box.max[0]); row <= tile_of(box.min[0]); ++row)
            for (auto column = tile_of(box.max[1]); column <= tile_of(box.min[1]); ++column)
                if (m_tiles.contains(row * tiles_side + column))
                    for (auto const* const corner : {box.min, box.max})
                        for (int axis = 0; axis < 3; ++axis)
                            put(by_tile[row * tiles_side + column], corner[axis]);
    }
    for (auto& [tile, bytes] : by_tile)
        m_tiles[tile][Section::buildings] = std::move(bytes);
}

void TerrainFile::section(std::uint32_t row, std::uint32_t column, Section kind, std::vector<std::uint8_t> bytes)
{
    if (row < tiles_side && column < tiles_side)
        m_tiles[row * tiles_side + column][kind] = std::move(bytes);
}

std::vector<std::uint8_t> TerrainFile::bytes(std::map<std::uint16_t, std::uint16_t> const& zones) const
{
    Bytes out(header_size + index_size);
    for (auto const area : m_areas)
    {
        auto const zone = zones.find(area);
        put(out, area, 2);
        put(out, zone != zones.end() ? zone->second : area, 2);
    }
    align(out, 8);
    for (auto const& [tile, sections] : m_tiles)
    {
        auto const start = out.size();
        set(out, header_size + std::size_t{tile} * 4, start / 8);
        out.resize(start + 8 + sections.size() * section_head);
        set(out, start, sections.size());
        std::size_t head = start + 8;
        for (auto const& [kind, bytes] : sections)
        {
            set(out, head, static_cast<std::uint32_t>(kind));
            set(out, head + 4, out.size() - start);
            set(out, head + 8, bytes.size());
            head += section_head;
            out.insert(out.end(), bytes.begin(), bytes.end());
            align(out, 8);
        }
    }
    set(out, 0, file_magic);
    set(out, 4, file_format);
    set(out, 8, static_cast<std::uint32_t>(m_expansion));
    set(out, 12, m_map);
    set(out, 16, out.size(), 8);
    set(out, 28, m_one_building ? flag_one_building : 0);
    set(out, 32, m_zone);
    set(out, 36, m_areas.size());
    set(out, 24, crc32_z(0, out.data() + header_size, out.size() - header_size));
    return out;
}

} // namespace cm::terrain
