// SPDX-License-Identifier: MIT
#include "terrain/Terrain.h"
#include "terrain/TerrainFile.h"

#include <cm/test/TempDir.h>

#include <boost/test/unit_test.hpp>
#include <zlib.h>

#include <array>
#include <cmath>
#include <fstream>
#include <limits>
#include <random>

using namespace cm;
using link::Expansion;
using namespace cm::terrain;

namespace
{

using Bytes = std::vector<std::uint8_t>;
constexpr float tile_yards = 1600.0F / 3.0F;
constexpr float square = tile_yards / 128;

// The tile (31, 31), all of the area 12 but its first chunk (87) and its last (88); (32, 32) all of 40. No ground.
Bytes two_tiles()
{
    TerrainFile file{Expansion::tbc, 0};
    Tile tile;
    tile.areas.fill(40);
    file.tile(32, 32, encode(tile));
    tile.areas.fill(12);
    tile.areas.front() = 87;
    tile.areas.back() = 88;
    file.tile(31, 31, encode(tile));
    file.section(31, 31, static_cast<Section>(99), Bytes(13, 0xEE)); // of a later program
    return file.bytes({{12, 12}, {87, 12}, {88, 12}});
}

void sign(Bytes& bytes)
{
    auto const crc = crc32_z(0, bytes.data() + header_size, bytes.size() - header_size);
    for (int b = 0; b < 4; ++b)
        bytes[static_cast<std::size_t>(24 + b)] = static_cast<std::uint8_t>(crc >> (8 * b));
}

Terrain good(TerrainFile const& file, Expansion e = Expansion::tbc, std::uint32_t map = 0)
{
    auto read = Terrain::parse(file.bytes(), e, map);
    BOOST_TEST_REQUIRE(read.has_value(), (read ? "" : read.error()));
    return std::move(*read);
}

// The tile (32, 32), whose first corner is the middle of the world: a tile of `heights` everywhere.
Tile flat(float height)
{
    Tile out;
    out.heights.resize(chunk_count);
    for (auto& chunk : out.heights)
        chunk.fill(height);
    return out;
}
Terrain of(Tile const& tile, std::vector<Box> const& buildings = {})
{
    TerrainFile file{Expansion::tbc, 0};
    file.tile(32, 32, encode(tile));
    file.buildings(buildings);
    return good(file);
}

// The point so many squares down the rows and along the columns of that tile.
Place at(Terrain const& terrain, double row, double column, float z)
{
    return terrain.at(static_cast<float>(-row * static_cast<double>(square)), static_cast<float>(-column * static_cast<double>(square)), z);
}

void is_near(float a, double b, double by = 0.002)
{
    BOOST_TEST(std::abs(static_cast<double>(a) - b) <= by, a << " is not " << b);
}

} // namespace

BOOST_AUTO_TEST_SUITE(terrain_file)

BOOST_AUTO_TEST_CASE(the_grid)
{
    BOOST_TEST(chunk_of(0, 0).value() == chunk_at(32, 32, 0, 0));
    BOOST_TEST(chunk_of(0.01F, 0.01F).value() == chunk_at(31, 31, 15, 15));
    BOOST_TEST(chunk_of(tile_yards - 0.01F, tile_yards - 0.01F).value() == chunk_at(31, 31, 0, 0));
    BOOST_TEST(chunk_of(-33.0F, 0).value() == chunk_at(32, 32, 0, 0));
    BOOST_TEST(chunk_of(-33.4F, 0).value() == chunk_at(32, 32, 1, 0));
    BOOST_TEST(chunk_of(0, -33.4F).value() == chunk_at(32, 32, 0, 1));
    // Farley: Azeroth_31_49.adt.
    auto const farley = chunk_of(-9462.66F, 16.19F).value();
    BOOST_TEST(tile_row(farley) == 49U);
    BOOST_TEST(tile_column(farley) == 31U);
    // In a chunk: the squares down and along.
    auto const spot = spot_of(-33.4F - square * 2.5F, -square * 7.25F).value();
    BOOST_TEST(spot.chunk == chunk_at(32, 32, 1, 0));
    BOOST_TEST(chunk_in_tile(spot.chunk) == 16U);
    is_near(static_cast<float>(spot.row), 2.5 + (33.4 - 100.0 / 3) / static_cast<double>(square), 1e-4);
    is_near(static_cast<float>(spot.column), 7.25, 1e-4);
    // The world's edges, and beyond.
    BOOST_TEST(chunk_of(17066.0F, 17066.0F).value() == 0U);
    BOOST_TEST(chunk_of(-17066.0F, -17066.0F).value() == world_chunks * world_chunks - 1);
    auto const nan = std::numeric_limits<float>::quiet_NaN();
    auto const inf = std::numeric_limits<float>::infinity();
    for (float const wrong : {17067.0F, -17067.0F, 1e30F, -1e30F, nan, inf, -inf})
    {
        BOOST_TEST(!chunk_of(wrong, 0).has_value());
        BOOST_TEST(!chunk_of(0, wrong).has_value());
    }
}

BOOST_AUTO_TEST_CASE(written_then_read)
{
    test::TempDir const dir{"cm_terrain"};
    auto const bytes = two_tiles();
    auto const path = dir / file_name(0);
    std::ofstream{path, std::ios::binary}.write(reinterpret_cast<char const*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    for (auto const& read : {Terrain::open(path, Expansion::tbc, 0), Terrain::parse(bytes, Expansion::tbc, 0)})
    {
        BOOST_TEST_REQUIRE(read.has_value(), (read ? "" : read.error()));
        BOOST_TEST(read->tiles() == 2U);
        BOOST_TEST(read->size() == bytes.size());
        BOOST_TEST(!read->one_building());
        BOOST_TEST(read->area(0.01F, 0.01F) == 88U);
        BOOST_TEST(read->area(tile_yards - 0.1F, tile_yards - 0.1F) == 87U);
        BOOST_TEST(read->area(tile_yards - 0.1F, 0.1F) == 12U);
        BOOST_TEST(read->area(0, 0) == 40U); // the next tile
        BOOST_TEST(read->area(-0.1F, -500.0F) == 40U);
        BOOST_TEST(read->area(0.1F, -0.1F) == 0U); // no tile
        BOOST_TEST(read->area(std::numeric_limits<float>::quiet_NaN(), 0) == 0U);
        BOOST_TEST(read->area(Chunk{0xFFFFFFFF}) == 0U);
        BOOST_TEST(!read->has_tile(Chunk{0xFFFFFFFF}));
    }
    BOOST_TEST((two_tiles() == bytes));
}

// As cm_extract does it: what is open stays as it was, and is there as long as someone has it.
BOOST_AUTO_TEST_CASE(replaced_while_it_is_open)
{
    test::TempDir const dir{"cm_terrain"};
    auto const bytes = two_tiles();
    auto const path = dir / file_name(0);
    std::ofstream{path, std::ios::binary}.write(reinterpret_cast<char const*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    auto open = Terrain::open(path, Expansion::tbc, 0);
    BOOST_TEST_REQUIRE(open.has_value());
#ifndef _WIN32 // there, a file that is seen stays under its name
    std::ofstream{dir / "new"} << "something else";
    std::filesystem::rename(dir / "new", path);
    BOOST_TEST(open->area(0.01F, 0.01F) == 88U);
#endif
    auto const moved = std::move(*open);
    BOOST_TEST(moved.area(0.01F, 0.01F) == 88U);
}

BOOST_AUTO_TEST_CASE(refused)
{
    auto const whole = two_tiles();
    auto const error = [](Bytes bytes, Expansion e = Expansion::tbc, std::uint32_t map = 0) {
        auto const read = Terrain::parse(std::move(bytes), e, map);
        return read ? std::string{} : read.error();
    };
    BOOST_TEST(error(whole).empty());
    BOOST_TEST(error(whole, Expansion::wotlk).contains("of another version (tbc, not wotlk)"));
    BOOST_TEST(error(whole, Expansion::tbc, 1).contains("of the map 0, not 1"));
    for (std::size_t size = 0; size < whole.size(); size += 101)
        BOOST_TEST(!error({whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(size)}).empty());
    auto other = whole;
    other[4] = 1;
    BOOST_TEST(error(other).contains("format 1, this program reads 2"));
    BOOST_TEST(error(other).contains("cm_extract --only terrain"));
    other = whole;
    other.back() ^= 1;
    BOOST_TEST(error(other).contains("checksum"));
    other = whole;
    other.push_back(0);
    BOOST_TEST(error(other).contains("its header says"));

    test::TempDir const dir{"cm_terrain"};
    auto const none = Terrain::open(dir / "0.cmt", Expansion::tbc, 0);
    BOOST_TEST_REQUIRE(!none.has_value());
    BOOST_TEST(none.error().contains("0.cmt"));
    std::ofstream{dir / "0.cmt"};
    BOOST_TEST(Terrain::open(dir / "0.cmt", Expansion::tbc, 0).error().contains("0.cmt: truncated"));
    BOOST_TEST(!Terrain::open(dir.path(), Expansion::tbc, 0).has_value());
}

// Signed, but wrong inside: each section wrong in its own way, then any byte: refused, or read within its bounds.
BOOST_AUTO_TEST_CASE(wrong_inside)
{
    auto tile = flat(10);
    tile.heights[3][7] = 11;
    tile.heights[4][7] = 90;
    tile.areas[1] = 5;
    tile.holes[1] = 1;
    tile.water = {{.chunk = 1, .level = 20}, {.chunk = 2, .rows = 1, .columns = 1, .level = 20, .squares = 1, .levels = {20, 21, 22, 23}}};
    auto const written = encode(tile);
    auto const error = [&](Section kind, auto&& change) {
        TerrainFile file{Expansion::tbc, 0};
        file.tile(32, 32, written);
        Box const box{{-10, -10, 0}, {0, 0, 10}};
        file.buildings({&box, 1});
        auto section = kind == Section::buildings ? Bytes(building_size) : written.sections.at(kind);
        change(section);
        file.section(32, 32, kind, section);
        auto const read = Terrain::parse(file.bytes(), Expansion::tbc, 0);
        return read ? std::string{} : read.error();
    };
    auto const nothing = [](Bytes&) {};
    auto const shorter = [](Bytes& bytes) { bytes.pop_back(); };
    auto const set = [](std::size_t at, std::uint8_t value) { return [=](Bytes& bytes) { bytes.at(at) = value; }; };
    auto const nan = [](std::size_t at) { return [=](Bytes& bytes) { bytes.at(at + 3) = 0x7F, bytes.at(at + 2) = 0xC0; }; };
    for (auto const kind : {Section::area, Section::ground, Section::water, Section::holes, Section::buildings})
        BOOST_TEST_CONTEXT("the section " << static_cast<int>(kind))
        {
            BOOST_TEST(error(kind, nothing).empty());
            BOOST_TEST(error(kind, [](Bytes& bytes) { bytes.resize(bytes.size() - 5); }).contains("its tile 2080"));
        }
    BOOST_TEST(!error(Section::area, shorter).empty());
    BOOST_TEST(!error(Section::ground, nan(8)).empty());          // the lowest of a chunk
    BOOST_TEST(!error(Section::ground, set(3 * 8 + 6, 1)).empty()); // its values, far out of the section
    BOOST_TEST(!error(Section::ground, set(3 * 8 + 4, 3)).empty()); // values of three bytes
    BOOST_TEST(!error(Section::ground, nan(256 * 8)).empty());    // the step of the first that has one
    BOOST_TEST(!error(Section::water, set(0, 200)).empty());      // so many pieces
    BOOST_TEST(!error(Section::water, set(8, 3)).empty());        // not by chunk
    BOOST_TEST(!error(Section::water, set(9, 4)).empty());        // not a liquid
    BOOST_TEST(!error(Section::water, set(10, 1)).empty());       // out of its chunk
    BOOST_TEST(!error(Section::water, set(13, 0)).empty());       // no column
    BOOST_TEST(!error(Section::water, nan(16)).empty());          // its level
    BOOST_TEST(!error(Section::water, set(32 + 13, 1)).empty());  // where its levels are
    BOOST_TEST(!error(Section::water, nan(56)).empty());          // one of them
    BOOST_TEST(!error(Section::buildings, nan(4)).empty());

    TerrainFile file{Expansion::tbc, 0};
    file.tile(32, 32, written);
    auto const whole = file.bytes();
    auto const tiles = header_size + index_size;
    std::mt19937 draw{3};
    int read_all = 0;
    for (int i = 0; i < 2000; ++i)
    {
        auto other = whole;
        for (int k = 0; k < 2; ++k)
        {
            std::array const places{tiles + draw() % 120, tiles + draw() % (other.size() - tiles), header_size + (32 * 64 + 32) * 4 + draw() % 4,
                                    std::size_t{36} + draw() % 4};
            other[places.at(static_cast<std::size_t>(i) % places.size())] = static_cast<std::uint8_t>(draw());
        }
        sign(other);
        if (auto const read = Terrain::parse(other, Expansion::tbc, 0))
        {
            ++read_all;
            for (int c = 0; c < 400; ++c)
                static_cast<void>(at(*read, 0.3 + c / 8 * 0.7, 0.4 + c % 8 * 8, 15));
        }
    }
    BOOST_TEST(read_all > 100);
    BOOST_TEST(read_all < 1900);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(where_is_this_point)

// Four triangles around the centre of a square, worked out by hand.
BOOST_AUTO_TEST_CASE(the_ground)
{
    auto tile = flat(100);
    auto& chunk = tile.heights[16 + 2]; // the second row of chunks, the third column
    // The square at its second row and fourth column.
    constexpr std::size_t corner = 1 * 17 + 3;
    chunk[corner] = 104;
    chunk[corner + 1] = 108;
    chunk[corner + 17] = 100;
    chunk[corner + 18] = 116;
    chunk[corner + 9] = 120;
    auto const terrain = of(tile);
    auto const height = [&](double down, double right) {
        auto const place = at(terrain, 8 + 1 + down, 16 + 3 + right, 200);
        BOOST_TEST((place.ground == Ground::known));
        return place.height;
    };
    is_near(height(0.001, 0.001), 104, 0.1);
    is_near(height(0.001, 0.999), 108, 0.1);
    is_near(height(0.999, 0.001), 100, 0.1);
    is_near(height(0.999, 0.999), 116, 0.1);
    is_near(height(0.5, 0.5), 120);
    is_near(height(0.25, 0.5), (106 + 120) / 2.0);        // the side of the lesser rows
    is_near(height(0.75, 0.5), (108 + 120) / 2.0);        // of the greater rows
    is_near(height(0.5, 0.25), (102 + 120) / 2.0);        // of the lesser columns
    is_near(height(0.5, 0.75), (112 + 120) / 2.0);        // of the greater columns
    is_near(height(0.1, 0.3), 104 + 4 * 0.3 + (120 - 106) * 0.2);
    is_near(height(0.6, 0.9), 108 + 8 * 0.6 + (120 - 112) * 0.2);
    BOOST_TEST(at(terrain, 8 + 7.5, 16 + 3.5, 200).height == 100.0F);
    BOOST_TEST(at(terrain, 3, 3, 200).height == 100.0F);
    // Out of the tile, out of the world.
    BOOST_TEST((at(terrain, -1, 0, 0).ground == Ground::none));
    BOOST_TEST((terrain.at(1e9F, 0, 0).ground == Ground::none));
    BOOST_TEST((terrain.at(-1, -1, std::numeric_limits<float>::quiet_NaN()).ground == Ground::none));
    // Under the ground, it is still said where the ground is.
    BOOST_TEST((at(terrain, 3, 3, -50).ground == Ground::known));
    BOOST_TEST(at(terrain, 3, 3, -50).height == 100.0F);
}

// Any chunk, against the heights themselves at its corners and centres: near them by a thousandth, whatever the relief.
BOOST_AUTO_TEST_CASE(near_the_clients_heights)
{
    std::mt19937 draw{5};
    auto tile = flat(0);
    for (std::size_t c = 0; c < chunk_count; ++c)
    {
        std::array constexpr reliefs{0.01F, 0.4F, 0.6F, 3.0F, 50.0F, 300.0F, 900.0F};
        std::uniform_real_distribution<float> height{-400.0F, -400.0F + reliefs.at(c % reliefs.size())};
        for (auto& value : tile.heights[c])
            value = height(draw) + static_cast<float>(c) * 5;
    }
    auto const terrain = of(tile);
    for (std::size_t c = 0; c < chunk_count; ++c)
        for (std::size_t h = 0; h < height_count; ++h)
        {
            auto const row = h / heights_row;
            auto const column = h % heights_row;
            if (row == 8 || column == 8)
                continue; // of the next chunk
            bool const centre = column > 8;
            double const down = static_cast<double>(c / 16 * 8 + row) + (centre ? 0.5 : 1e-5);
            double const right = static_cast<double>(c % 16 * 8) + (centre ? static_cast<double>(column) - 9 + 0.5 : static_cast<double>(column) + 1e-5);
            auto const relief = std::ranges::max(tile.heights[c]) - std::ranges::min(tile.heights[c]);
            // What is not measured on the very corner, on a slope, and the coordinates of the point themselves.
            is_near(at(terrain, down, right, 5000).height, static_cast<double>(tile.heights[c][h]), 0.0011 + static_cast<double>(relief) * 1e-4 + (relief > 100 ? 0.01 : 0));
        }
}

BOOST_AUTO_TEST_CASE(holes)
{
    auto tile = flat(10);
    tile.holes[0] = 1U << (1 * 4 + 2); // the squares of the rows 2 and 3, of the columns 4 and 5
    tile.water = {{.chunk = 0, .level = 12}};
    auto const terrain = of(tile);
    for (auto const& [row, column] : {std::pair{2.5, 4.5}, {3.9, 5.9}, {2.1, 5.1}})
    {
        auto const place = at(terrain, row, column, 11);
        BOOST_TEST((place.ground == Ground::hole));
        BOOST_TEST(place.height == 0.0F);
        BOOST_TEST_REQUIRE(place.water.has_value());
        BOOST_TEST(!place.water->depth.has_value()); // down to where, nobody knows
    }
    for (auto const& [row, column] : {std::pair{1.9, 4.5}, {4.1, 4.5}, {2.5, 3.9}, {2.5, 6.1}, {4.5, 2.5}})
        BOOST_TEST((at(terrain, row, column, 11).ground == Ground::known));
    BOOST_TEST((at(terrain, 8 + 2.5, 4.5, 11).ground == Ground::known)); // the next chunk
}

// A building's box from 2 to 6 squares both ways, from 5 yards under the ground (at 10) to 20 over it.
BOOST_AUTO_TEST_CASE(where_a_building_is)
{
    Box const inn{{-6 * square, -6 * square, 5}, {-2 * square, -2 * square, 30}};
    auto const terrain = of(flat(10), {inn});
    auto const ground = [&](double row, double column, float z) { return at(terrain, row, column, z).ground; };
    BOOST_TEST((ground(4, 4, 15) == Ground::building));   // a floor may be between
    BOOST_TEST((ground(4, 4, 100) == Ground::building));  // or its roof
    BOOST_TEST((ground(4, 4, 7) == Ground::building));    // in its cellar
    BOOST_TEST((ground(4, 4, 10.05F) == Ground::known));  // on the ground itself, before its door
    BOOST_TEST((ground(4, 4, 9.95F) == Ground::known));
    BOOST_TEST((ground(4, 4, 4) == Ground::known));       // under all of it
    BOOST_TEST((ground(1.9, 4, 15) == Ground::known));    // beside it, on each side
    BOOST_TEST((ground(6.1, 4, 15) == Ground::known));
    BOOST_TEST((ground(4, 1.9, 15) == Ground::known));
    BOOST_TEST((ground(4, 6.1, 15) == Ground::known));
    BOOST_TEST(at(terrain, 4, 4, 15).height == 10.0F); // that of the terrain, said all the same
    BOOST_TEST(at(terrain, 4, 4, 15).building);
    BOOST_TEST(at(terrain, 4, 4, 10).building);
    BOOST_TEST(!at(terrain, 4, 4, 100).building); // over it, not in it
    BOOST_TEST(!at(terrain, 4, 4, 4).building);
    BOOST_TEST(!at(terrain, 1, 4, 15).building);

    // All of it under the ground, a cave: who walks above is not on it.
    Box const cave{{-6 * square, -6 * square, -50}, {-2 * square, -2 * square, 9}};
    auto const over = of(flat(10), {cave});
    BOOST_TEST((at(over, 4, 4, 15).ground == Ground::known));
    BOOST_TEST((at(over, 4, 4, -20).ground == Ground::building));

    // On four tiles: each of them that is there has it. The same twice is one.
    TerrainFile file{Expansion::tbc, 0};
    for (auto const& [row, column] : {std::pair{31U, 31U}, {31U, 32U}, {32U, 32U}})
        file.tile(row, column, encode(flat(10)));
    std::vector const twice(2, Box{{-20, -20, 0}, {20, 20, 30}});
    file.buildings(twice);
    auto const four = good(file);
    BOOST_TEST((four.at(10, 10, 20).ground == Ground::building));
    BOOST_TEST((four.at(10, -10, 20).ground == Ground::building));
    BOOST_TEST((four.at(-10, -10, 20).ground == Ground::building));
    BOOST_TEST((four.at(-10, 10, 20).ground == Ground::none)); // no tile
    BOOST_TEST((four.at(30, 10, 20).ground == Ground::known));

    // A map that is one building: nothing of it is known but its zone.
    TerrainFile const jail{Expansion::tbc, 34, 717, true};
    auto const inside = good(jail, Expansion::tbc, 34);
    BOOST_TEST(inside.one_building());
    auto const cell = inside.at(1, 2, 3);
    BOOST_TEST((cell.ground == Ground::none));
    BOOST_TEST(cell.building);
    BOOST_TEST(cell.zone == 717U);
    BOOST_TEST(cell.area == 717U);
    BOOST_TEST(cell.subzone() == 0U);
}

BOOST_AUTO_TEST_CASE(water)
{
    auto tile = flat(10);
    for (std::size_t h = 0; h < height_count; ++h)
        tile.heights[1][h] = 20; // a bank
    tile.water = {{.chunk = 0, .level = 15},
                  {.chunk = 1, .level = 15},
                  // Four squares, of which the first of the first row and the last of the second.
                  {.chunk = 2, .kind = Liquid::magma, .row = 2, .column = 4, .rows = 2, .columns = 2, .type = 3, .level = 12, .squares = 0b1001},
                  // From 12 to 14 along the columns, and up by 1 down the rows.
                  {.chunk = 3, .row = 0, .column = 0, .rows = 1, .columns = 1, .level = 12, .squares = 1, .levels = {12, 14, 13, 15}},
                  // Two, one over the other.
                  {.chunk = 5, .kind = Liquid::ocean, .type = 2, .level = 11},
                  {.chunk = 5, .kind = Liquid::slime, .type = 21, .level = 14}};
    auto const terrain = of(tile);
    auto const place = [&](std::size_t chunk, double row, double column, float z) { return at(terrain, row, static_cast<double>(chunk) * 8 + column, z).water; };

    auto const lake = place(0, 4, 4, 12);
    BOOST_TEST_REQUIRE(lake.has_value());
    BOOST_TEST((lake->kind == Liquid::water));
    BOOST_TEST(lake->level == 15.0F);
    BOOST_TEST(lake->above == 3.0F);
    BOOST_TEST(lake->depth.value() == 5.0F);
    BOOST_TEST(place(0, 4, 4, 40)->above == -25.0F); // over it
    BOOST_TEST(place(0, 4, 4, 9.995F).has_value());  // on its ground
    BOOST_TEST(!place(0, 4, 4, 9.9F).has_value());   // under its ground: dry
    BOOST_TEST(!place(1, 4, 4, 25).has_value());     // it goes on under the bank
    BOOST_TEST(!place(1, 4, 4, 12).has_value());

    BOOST_TEST_REQUIRE(place(2, 2.5, 4.5, 11).has_value());
    BOOST_TEST((place(2, 2.5, 4.5, 11)->kind == Liquid::magma));
    BOOST_TEST(place(2, 2.5, 4.5, 11)->type == 3U);
    BOOST_TEST(place(2, 3.5, 5.5, 11).has_value());
    for (auto const& [row, column] : {std::pair{2.5, 5.5}, {3.5, 4.5}, {1.5, 4.5}, {4.5, 5.5}, {2.5, 3.5}, {3.5, 6.5}})
        BOOST_TEST(!place(2, row, column, 11).has_value());

    is_near(place(3, 0.25, 0.5, 11)->level, 13.25);
    is_near(place(3, 0.75, 0.1, 11)->level, 12.95);
    BOOST_TEST(!place(4, 4, 4, 11).has_value());

    BOOST_TEST((place(5, 4, 4, 10.5F)->kind == Liquid::ocean)); // in both: the first
    BOOST_TEST((place(5, 4, 4, 12)->kind == Liquid::slime));    // over the first, in the second
    BOOST_TEST((place(5, 4, 4, 30)->kind == Liquid::slime));    // the highest under it
    BOOST_TEST(place(5, 4, 4, 14.005F)->type == 21U);
}

BOOST_AUTO_TEST_CASE(zones)
{
    auto tile = flat(0);
    tile.areas.fill(12);
    tile.areas[1] = 87;
    tile.areas[2] = 0;
    tile.areas[3] = 4000; // whose zone the writer does not know
    for (std::uint32_t const whole : {0U, 1337U})
    {
        TerrainFile file{Expansion::tbc, 0, whole};
        file.tile(32, 32, encode(tile));
        auto const read = Terrain::parse(file.bytes({{12, 12}, {87, 12}, {5, 6}}), Expansion::tbc, 0);
        BOOST_TEST_REQUIRE(read.has_value());
        auto const goldshire = at(*read, 1, 9, 5);
        BOOST_TEST(goldshire.zone == 12U);
        BOOST_TEST(goldshire.area == 87U);
        BOOST_TEST(goldshire.subzone() == 87U);
        auto const elwynn = at(*read, 1, 1, 5);
        BOOST_TEST(elwynn.zone == 12U);
        BOOST_TEST(elwynn.area == 12U);
        BOOST_TEST(elwynn.subzone() == 0U);
        BOOST_TEST(at(*read, 1, 17, 5).zone == whole);
        BOOST_TEST(at(*read, 1, 17, 5).area == whole);
        BOOST_TEST(at(*read, 1, 25, 5).zone == 4000U);
    }
}

BOOST_AUTO_TEST_SUITE_END()
