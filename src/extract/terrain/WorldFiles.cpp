// SPDX-License-Identifier: MIT
#include "extract/terrain/WorldFiles.h"

#include "extract/terrain/Parts.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <optional>
#include <utility>

namespace cm::extract
{

namespace
{

using View = std::span<const std::uint8_t>;
using Done = cm::expected<void, std::string>;

constexpr double world_corner = 32 * 1600.0 / 3.0; // the greatest x and y

// Empty when it begins out of them.
View from(View bytes, std::size_t at) noexcept
{
    return at <= bytes.size() ? bytes.subspan(at) : View{};
}

// The levels at the corners of a piece, if they are not all the same. A corner no square with water touches has any value
// in the client's files: it takes the level of the others.
void set_levels(terrain::WaterPiece& piece, std::vector<float> levels)
{
    auto const side = piece.columns + std::size_t{1};
    std::vector<bool> touched(levels.size());
    for (std::size_t row = 0; row < piece.rows; ++row)
        for (std::size_t column = 0; column < piece.columns; ++column)
            if ((piece.squares >> (row * piece.columns + column) & 1) != 0)
                for (auto const corner : {row * side + column, row * side + column + 1, (row + 1) * side + column, (row + 1) * side + column + 1})
                    touched[corner] = true;
    bool any = false;
    float low = 0;
    float high = 0;
    for (std::size_t i = 0; i < levels.size(); ++i)
        if (touched[i])
        {
            low = any ? std::min(low, levels[i]) : levels[i];
            high = any ? std::max(high, levels[i]) : levels[i];
            any = true;
        }
    piece.level = low;
    if (low == high)
        return;
    for (std::size_t i = 0; i < levels.size(); ++i)
        if (!touched[i])
            levels[i] = low;
    piece.levels = std::move(levels);
}

bool good_levels(terrain::WaterPiece const& piece) noexcept
{
    return good_level(piece.level) && std::ranges::all_of(piece.levels, good_level);
}

// The water of a chunk as the three versions have it: one after the other, for each bit of its flags.
Done read_chunk_water(View chunk, std::uint32_t flags, std::uint8_t at, link::Expansion version, std::uint32_t map,
                      std::vector<terrain::WaterPiece>& out)
{
    bytes::Reader head{from(chunk, 0x60)};
    auto const start = head.u32();
    auto const size = head.u32();
    if (size <= 8)
        return {};
    bytes::Reader r{from(chunk, start)};
    for (std::uint32_t slot = 0; slot < 4; ++slot)
    {
        if ((flags & 4U << slot) == 0)
            continue;
        terrain::WaterPiece piece{.chunk = at, .kind = static_cast<terrain::Liquid>(slot), .type = static_cast<std::uint16_t>(slot + 1), .squares = 0};
        constexpr std::uint32_t outland = 530;
        constexpr std::uint16_t green_lava = 15;
        if (version == link::Expansion::wotlk && map == outland && piece.kind == terrain::Liquid::magma)
            piece.type = green_lava;
        r.skip(8); // its least and greatest levels, also of the corners that show nothing
        std::vector<float> levels;
        for (int i = 0; i < 9 * 9; ++i)
        {
            r.skip(4); // its depth, or how its picture flows
            levels.push_back(r.f32());
        }
        for (int i = 0; i < 64; ++i)
            if ((r.u8() & 0xF) != 0xF)
                piece.squares |= 1ULL << i;
        r.skip(4 + 2 * 40); // currents
        if (!r.ok())
            return cm::unexpected(std::string{"damaged (the water of a chunk)"});
        if (piece.squares == 0)
            continue;
        set_levels(piece, std::move(levels));
        if (!good_levels(piece))
            return cm::unexpected(std::string{"damaged (the level of a water)"});
        out.push_back(std::move(piece));
    }
    return {};
}

// That of 3.3.5a, of the whole tile: 256 x {where its pieces are, how many, which squares are deep or have fish}.
Done read_tile_water(View body, LiquidKinds const& kinds, std::vector<terrain::WaterPiece>& out)
{
    auto const fail = [] { return cm::unexpected(std::string{"damaged (its water)"}); };
    constexpr std::uint32_t most = 16; // of a chunk; the client's have two
    for (std::size_t c = 0; c < terrain::chunk_count; ++c)
    {
        bytes::Reader head{from(body, c * 12)};
        auto const start = head.u32();
        auto const count = head.u32();
        if (!head.ok() || count > most)
            return fail();
        bytes::Reader r{from(body, start)};
        for (std::uint32_t i = 0; i < count; ++i)
        {
            terrain::WaterPiece piece{.chunk = static_cast<std::uint8_t>(c)};
            piece.type = r.u16();
            auto const shape = r.u16();
            piece.level = r.f32();
            r.skip(4); // its greatest level
            piece.column = r.u8();
            piece.row = r.u8();
            piece.columns = r.u8();
            piece.rows = r.u8();
            auto const shown = r.u32();
            auto const data = r.u32();
            if (!r.ok() || piece.rows == 0 || piece.columns == 0 || piece.row + piece.rows > terrain::squares_side ||
                piece.column + piece.columns > terrain::squares_side)
                return fail();
            auto const kind = kinds.find(piece.type);
            if (kind == kinds.end())
                return cm::unexpected(std::format("a water of a type LiquidType has not: {}", piece.type));
            piece.kind = kind->second;
            auto const squares = std::size_t{piece.rows} * piece.columns;
            auto const all = squares == 64 ? ~0ULL : (1ULL << squares) - 1;
            piece.squares = all;
            if (shown != 0)
            {
                bytes::Reader bits{from(body, shown)};
                piece.squares = 0;
                for (std::size_t b = 0; b < (squares + 7) / 8; ++b)
                    piece.squares |= std::uint64_t{bits.u8()} << (8 * b);
                piece.squares &= all;
                if (!bits.ok())
                    return fail();
            }
            if (piece.squares == 0)
                continue;
            // The levels at the corners come first in the shapes 0 and 1; the others are flat.
            if (data != 0 && shape <= 1)
            {
                bytes::Reader corners{from(body, data)};
                std::vector<float> levels((piece.rows + std::size_t{1}) * (piece.columns + std::size_t{1}));
                for (auto& level : levels)
                    level = corners.f32();
                if (!corners.ok())
                    return fail();
                set_levels(piece, std::move(levels));
            }
            if (!good_levels(piece))
                return cm::unexpected(std::string{"damaged (the level of a water)"});
            out.push_back(std::move(piece));
        }
    }
    return {};
}

// The names a file has, and what it places by them. The names of the buildings are asked for by their number in a list of where they begin.
struct Names
{
    View texts;
    View starts;
    [[nodiscard]] std::optional<std::string> name(std::uint32_t number) const
    {
        bytes::Reader r{from(starts, std::size_t{number} * 4)};
        auto const start = r.u32();
        auto text = r.ok() ? text_at(texts, start) : std::string{};
        return text.empty() ? std::nullopt : std::optional{std::move(text)};
    }
};

// y from the file's x, x from its z, both the other way round; its y is up. `corner`: 0 for the one building of a map without tiles.
std::array<float, 3> place_of(bytes::Reader& r, double corner)
{
    auto const x = r.f32();
    auto const y = r.f32();
    auto const z = r.f32();
    return {static_cast<float>(corner - static_cast<double>(z)), static_cast<float>(corner - static_cast<double>(x)), y};
}

Done read_placements(View body, Names const& names, bool buildings, double corner, std::vector<Placed>& out)
{
    for (bytes::Reader r{body}; r.remaining() >= (buildings ? 64U : 36U);)
    {
        Placed one;
        one.building = buildings;
        auto const number = r.u32();
        r.skip(4); // its own number: the same on each of the tiles it is on
        one.where = place_of(r, corner);
        for (auto& value : one.degrees)
            value = r.f32();
        if (buildings)
        {
            auto const least = place_of(r, corner);
            auto const most = place_of(r, corner);
            for (std::size_t i = 0; i < 3; ++i)
            {
                one.box.min[i] = std::min(least[i], most[i]);
                one.box.max[i] = std::max(least[i], most[i]);
            }
            r.skip(2);
            one.set = r.u16();
            one.name_set = r.u16();
            r.skip(2);
        }
        else
        {
            one.scale = static_cast<float>(r.u16()) / 1024;
            r.skip(2);
        }
        auto name = names.name(number);
        auto const good = [](auto const& values) { return std::ranges::all_of(values, good_level); };
        if (!name || !good(one.where) || !good(one.degrees) || !good(one.box.min) || !good(one.box.max) || !(one.scale > 0))
            return cm::unexpected(std::string{buildings ? "damaged (the place of a building)" : "damaged (the place of an object)"});
        one.model = std::move(*name);
        out.push_back(std::move(one));
    }
    return {};
}

} // namespace

cm::expected<MapTiles, std::string> read_wdt(View bytes)
{
    MapTiles out;
    bool head = false;
    bool main = false;
    View texts;
    View places;
    bool const whole = each_part(bytes, [&](std::uint32_t name, View body) {
        bytes::Reader r{body};
        if (name == part("MPHD"))
        {
            out.one_building = (r.u32() & 1) != 0;
            head = r.ok();
        }
        else if (name == part("MAIN"))
        {
            for (std::size_t t = 0; t < terrain::tile_count; ++t)
            {
                out.tiles[t] = (r.u32() & 1) != 0;
                r.skip(4);
            }
            main = r.ok();
        }
        else if (name == part("MWMO"))
            texts = body;
        else if (name == part("MODF"))
            places = body;
        return true;
    });
    if (!whole || !head || !main)
        return cm::unexpected(std::string{"damaged (not a whole WDT)"});
    if (out.one_building)
    {
        constexpr std::array<std::uint8_t, 4> first{};
        if (auto const read = read_placements(places, Names{texts, first}, true, 0, out.placed); !read)
            return cm::unexpected(read.error());
    }
    return out;
}

cm::expected<AdtTile, std::string> read_adt(View bytes, link::Expansion version, std::uint32_t map, LiquidKinds const& kinds)
{
    AdtTile out;
    out.tile.heights.resize(terrain::chunk_count);
    std::bitset<terrain::chunk_count> read;
    std::vector<terrain::WaterPiece> of_tile;
    Names objects;
    Names buildings;
    View objects_at;
    View buildings_at;
    Done good;
    auto const wrong = [&](std::string what) {
        good = cm::unexpected(std::move(what));
        return false;
    };
    auto const chunk = [&](View body) {
        bytes::Reader r{body};
        auto const flags = r.u32();
        auto const column = r.u32();
        auto const row = r.u32();
        r.skip(8);
        auto const heights = r.u32(); // where: from the chunk's own head, 8 bytes before
        r.skip(0x34 - 0x18);
        auto const area = r.u32();
        r.skip(4);
        auto const holes = r.u16();
        r.skip(0x70 - 0x3E);
        auto const base = r.f32();
        if (!r.ok() || row >= terrain::chunks_side || column >= terrain::chunks_side)
            return wrong("damaged (a chunk)");
        auto const at = std::size_t{row} * terrain::chunks_side + column;
        out.areas[at] = area;
        out.tile.holes[at] = holes;
        bytes::Reader ground{heights >= 8 ? from(body, heights - 8) : View{}};
        if (ground.u32() != part("MCVT"))
            return wrong("damaged (the ground of a chunk)");
        ground.skip(4);
        for (auto& height : out.tile.heights[at])
        {
            height = base + ground.f32();
            if (!good_level(height))
                return wrong("damaged (the ground of a chunk)");
        }
        if (!ground.ok())
            return wrong("damaged (the ground of a chunk)");
        if (!read.test(at))
            good = read_chunk_water(body, flags, static_cast<std::uint8_t>(at), version, map, out.tile.water);
        read.set(at);
        return good.has_value();
    };
    bool const whole = each_part(bytes, [&](std::uint32_t name, View body) {
        if (name == part("MCNK"))
            return chunk(body);
        if (name == part("MH2O") && version == link::Expansion::wotlk)
            good = read_tile_water(body, kinds, of_tile);
        else if (name == part("MMDX"))
            objects.texts = body;
        else if (name == part("MMID"))
            objects.starts = body;
        else if (name == part("MWMO"))
            buildings.texts = body;
        else if (name == part("MWID"))
            buildings.starts = body;
        else if (name == part("MDDF"))
            objects_at = body;
        else if (name == part("MODF"))
            buildings_at = body;
        return good.has_value();
    });
    if (good)
        good = read_placements(buildings_at, buildings, true, world_corner, out.placed);
    if (good)
        good = read_placements(objects_at, objects, false, world_corner, out.placed);
    if (!good)
        return cm::unexpected(good.error());
    if (!whole || !read.all())
        return cm::unexpected("damaged (" + std::to_string(read.count()) + " chunks of 256)");
    // The client looks at that of the chunks first.
    std::ranges::move(of_tile, std::back_inserter(out.tile.water));
    std::ranges::stable_sort(out.tile.water, {}, &terrain::WaterPiece::chunk);
    return out;
}

} // namespace cm::extract
