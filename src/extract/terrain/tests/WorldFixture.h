// SPDX-License-Identifier: MIT
// The world of a small client, made by the test: its tables, the tiles of its maps. Nothing of Blizzard's in it.
#pragma once

#include "extract/client/tests/ClientFixture.h"
#include "extract/terrain/WorldFiles.h"

#include <cm/bytes/Writer.h>
#include <cm/link/Expansion.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cm::extract::test
{

inline void part(bytes::Writer& w, std::string_view name, std::span<const std::uint8_t> body)
{
    for (auto it = name.rbegin(); it != name.rend(); ++it)
        w.u8(static_cast<std::uint8_t>(*it));
    w.u32(static_cast<std::uint32_t>(body.size()));
    w.bytes(body);
}

struct TilePlace
{
    std::uint32_t row = 0;
    std::uint32_t column = 0;
};

inline Bytes make_wdt(std::vector<TilePlace> const& tiles, bool one_building = false)
{
    Bytes head(32);
    head[0] = one_building ? 1 : 0;
    Bytes main(terrain::tile_count * 8);
    for (auto const& t : tiles)
        main[(t.row * 64 + t.column) * 8] = 1;
    bytes::Writer w{main.size() + 100};
    part(w, "MVER", Bytes{18, 0, 0, 0});
    part(w, "MPHD", head);
    part(w, "MAIN", main);
    return std::move(w).take();
}

// Water as a chunk has it (MCLQ): a level at each corner, which squares show it.
struct OldWater
{
    std::array<float, 81> levels{};
    std::uint64_t squares = ~0ULL;
};
// As 3.3.5a has it for a tile (MH2O).
struct NewWater
{
    std::uint8_t chunk = 0;
    std::uint16_t type = 1;
    std::uint16_t shape = 0;
    float least = 0;
    float greatest = 0;
    std::uint8_t column = 0;
    std::uint8_t row = 0;
    std::uint8_t columns = 8;
    std::uint8_t rows = 8;
    std::optional<std::uint64_t> squares = {}; // none: all
    std::vector<float> levels = {};            // none: no data
};

struct AdtSource
{
    std::array<std::uint32_t, 256> areas{};
    std::array<float, 256> bases{}; // added to the heights of a chunk
    std::map<std::uint32_t, terrain::Heights> heights; // by chunk; the others are flat
    std::array<std::uint16_t, 256> holes{};
    std::map<std::uint32_t, std::map<std::uint32_t, OldWater>> old_water; // by chunk, then 0 river, 1 ocean, 2 magma, 3 slime
    std::vector<NewWater> new_water;                                      // by chunk
    std::vector<std::array<float, 6>> buildings;                          // as the file has them: x, height, z twice
};

inline AdtSource all_of(std::uint32_t area)
{
    AdtSource out;
    out.areas.fill(area);
    return out;
}

inline Bytes make_new_water(std::vector<NewWater> const& pieces)
{
    Bytes out(256 * 12);
    auto const put = [&](std::size_t at, std::uint64_t value, std::size_t size) {
        for (std::size_t b = 0; b < size; ++b)
            out[at + b] = static_cast<std::uint8_t>(value >> (8 * b));
    };
    for (std::uint32_t c = 0; c < 256; ++c)
    {
        auto const count = std::ranges::count(pieces, c, &NewWater::chunk);
        if (count == 0)
            continue;
        put(c * 12, out.size(), 4);
        put(c * 12 + 4, static_cast<std::uint64_t>(count), 4);
        auto at = out.size();
        out.resize(at + static_cast<std::size_t>(count) * 24);
        for (auto const& piece : pieces)
        {
            if (piece.chunk != c)
                continue;
            put(at, piece.type, 2);
            put(at + 2, piece.shape, 2);
            put(at + 4, std::bit_cast<std::uint32_t>(piece.least), 4);
            put(at + 8, std::bit_cast<std::uint32_t>(piece.greatest), 4);
            out[at + 12] = piece.column;
            out[at + 13] = piece.row;
            out[at + 14] = piece.columns;
            out[at + 15] = piece.rows;
            if (piece.squares)
            {
                put(at + 16, out.size(), 4);
                auto const bytes = (std::size_t{piece.rows} * piece.columns + 7) / 8;
                out.resize(out.size() + bytes);
                put(out.size() - bytes, *piece.squares, bytes);
            }
            if (!piece.levels.empty())
            {
                put(at + 20, out.size(), 4);
                for (float const level : piece.levels)
                {
                    out.resize(out.size() + 4);
                    put(out.size() - 4, std::bit_cast<std::uint32_t>(level), 4);
                }
            }
            at += 24;
        }
    }
    return out;
}

inline Bytes make_adt(AdtSource const& source)
{
    bytes::Writer w{256 * 800};
    part(w, "MVER", Bytes{18, 0, 0, 0});
    if (!source.buildings.empty())
    {
        bytes::Writer all{256};
        for (auto const& box : source.buildings)
        {
            for (int i = 0; i < 8; ++i)
                all.u32(7);
            for (float const edge : box)
                all.f32(edge);
            all.u32(0);
            all.u32(0);
        }
        part(w, "MODF", std::move(all).take());
    }
    if (!source.new_water.empty())
        part(w, "MH2O", make_new_water(source.new_water));
    for (std::uint32_t i = 0; i < 256; ++i)
    {
        constexpr std::uint32_t ground = 0x88;                     // from the chunk's head, 8 bytes before its first
        constexpr std::uint32_t water = ground + 8 + 145 * 4 + 12; // something between them, as in the client's
        auto const own = source.old_water.find(i);
        std::uint32_t flags = 1;
        std::uint32_t size = 8;
        if (own != source.old_water.end())
            for (auto const& [slot, piece] : own->second)
            {
                flags |= 4U << slot;
                size += 0x324;
            }
        bytes::Writer chunk{1024};
        chunk.u32(flags);
        chunk.u32(i % 16); // the column
        chunk.u32(i / 16);
        chunk.u32(0);
        chunk.u32(0);
        chunk.u32(ground);
        for (int n = 0; n < 7; ++n)
            chunk.u32(0);
        chunk.u32(source.areas[i]);
        chunk.u32(0);
        chunk.u32(source.holes[i] | 0xABCD0000U); // the other half is not ours
        for (int n = 0; n < 8; ++n)
            chunk.u32(0);
        chunk.u32(water);
        chunk.u32(size);
        chunk.f32(1234); // the place of its corner
        chunk.f32(5678);
        chunk.f32(source.bases[i]);
        for (int n = 0; n < 3; ++n)
            chunk.u32(0);
        auto const heights = source.heights.find(i);
        bytes::Writer values{600};
        for (std::size_t h = 0; h < terrain::height_count; ++h)
            values.f32(heights != source.heights.end() ? heights->second[h] : 0);
        part(chunk, "MCVT", std::move(values).take());
        for (int n = 0; n < 3; ++n)
            chunk.u32(0x55555555);
        bytes::Writer waters{8};
        if (own != source.old_water.end())
            for (auto const& [slot, piece] : own->second)
            {
                waters.f32(-1);
                waters.f32(1);
                for (float const level : piece.levels)
                {
                    waters.u32(0x01020304);
                    waters.f32(level);
                }
                constexpr std::array<std::uint8_t, 4> shown{0x44, 0x01, 0x46, 0x03};
                for (int s = 0; s < 64; ++s)
                    waters.u8((piece.squares >> s & 1) != 0 ? shown.at(slot) : 0x0F);
                for (int n = 0; n < 21; ++n)
                    waters.u32(0);
            }
        part(chunk, "MCLQ", std::move(waters).take());
        part(w, "MCNK", std::move(chunk).take());
    }
    return std::move(w).take();
}

// A table of any shape: the words that are not 0, by record; a text is put among its strings.
struct TableSource
{
    using Cell = std::pair<std::uint32_t, std::uint32_t>; // word, value
    std::uint32_t record_size = 0;
    std::vector<std::vector<std::uint32_t>> records = {};
    std::string strings = std::string(1, '\0');

    void add(std::vector<Cell> const& cells, std::uint32_t text_word = 0, std::string const& text = {})
    {
        auto& record = records.emplace_back(record_size / 4);
        for (auto const& [word, value] : cells)
            record[word] = value;
        if (!text.empty())
        {
            record[text_word] = static_cast<std::uint32_t>(strings.size());
            strings += text + '\0';
        }
    }
    [[nodiscard]] Bytes bytes() const
    {
        bytes::Writer w{4096};
        w.u32(0x43424457); // "WDBC"
        w.u32(static_cast<std::uint32_t>(records.size()));
        w.u32(record_size / 4);
        w.u32(record_size);
        w.u32(static_cast<std::uint32_t>(strings.size()));
        for (auto const& record : records)
            for (auto const word : record)
                w.u32(word);
        for (char const c : strings)
            w.u8(static_cast<std::uint8_t>(c));
        return std::move(w).take();
    }
};

inline Bytes make_maps(link::Expansion e, std::vector<std::pair<std::uint32_t, std::string>> const& maps)
{
    constexpr std::array sizes{168U, 500U, 264U};
    constexpr std::array zones{19U, 27U, 22U};
    auto const version = static_cast<std::size_t>(e);
    TableSource out{sizes.at(version)};
    for (auto const& [id, name] : maps)
        out.add({{0, id}, {zones.at(version), id == 34 ? 717U : 0U}}, 1, name);
    return out.bytes();
}

inline constexpr std::string_view west_tile = "World\\Maps\\Azeroth\\Azeroth_31_49.adt";
inline constexpr std::string_view east_tile = "World\\Maps\\Azeroth\\Azeroth_32_49.adt";

// Elwynn Forest (12) and Goldshire (87) in it, on two tiles of the map 0; Durotar (14) on the map 1; the map 34, one building,
// all in the area 717; and the map 25, that has no file.
inline Client world_client(link::Expansion e)
{
    Client client{e};
    client.table("Map", make_maps(e, {{0, "Azeroth"}, {1, "Kalimdor"}, {34, "StormwindJail"}, {25, "ScottTest"}}));
    constexpr std::array sizes{100U, 140U, 144U};
    TableSource areas{sizes.at(static_cast<std::size_t>(e))};
    areas.add({{0, 12}});
    areas.add({{0, 87}, {2, 12}});
    areas.add({{0, 9}, {2, 87}}); // a part of the part
    areas.add({{0, 14}});
    areas.add({{0, 717}});
    client.table("AreaTable", areas.bytes());
    if (e == link::Expansion::wotlk)
    {
        TableSource liquids{180};
        liquids.add({{0, 1}, {3, 0}});
        liquids.add({{0, 2}, {3, 1}});
        liquids.add({{0, 3}, {3, 2}});
        liquids.add({{0, 5}, {3, 0}}); // Slow Water
        liquids.add({{0, 21}, {3, 3}});
        client.table("LiquidType", liquids.bytes());
    }
    client.put(client.world, "World\\Maps\\Azeroth\\Azeroth.wdt", make_wdt({{49, 31}, {49, 32}}));
    client.put(client.world, std::string{west_tile}, make_adt(all_of(12)));
    auto goldshire = all_of(12);
    goldshire.areas[5 * 16 + 3] = 87;
    goldshire.areas[5 * 16 + 4] = 9;
    goldshire.areas[6 * 16 + 3] = 999; // not in AreaTable
    client.put(client.world, std::string{east_tile}, make_adt(goldshire));
    client.put(client.world, "World\\Maps\\Kalimdor\\Kalimdor.wdt", make_wdt({{10, 20}}));
    client.put(client.world, "World\\Maps\\Kalimdor\\Kalimdor_20_10.adt", make_adt(all_of(14)));
    client.put(client.world, "World\\Maps\\StormwindJail\\StormwindJail.wdt", make_wdt({}, true));
    return client;
}

} // namespace cm::extract::test
