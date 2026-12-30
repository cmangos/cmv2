// SPDX-License-Identifier: MIT
#include "extract/terrain/tests/WorldFixture.h"

#include <boost/test/unit_test.hpp>

#include <limits>

using namespace cm;
using namespace cm::extract;
using namespace cm::extract::test;
using link::Expansion;
using terrain::Liquid;

namespace
{

LiquidKinds const kinds{{1, Liquid::water}, {2, Liquid::ocean}, {3, Liquid::magma}, {5, Liquid::water}, {21, Liquid::slime}};

AdtTile good(AdtSource const& source, Expansion e = Expansion::wotlk, std::uint32_t map = 0)
{
    auto read = read_adt(make_adt(source), e, map, kinds);
    BOOST_TEST_REQUIRE(read.has_value(), (read ? "" : read.error()));
    return std::move(*read);
}
std::string bad(AdtSource const& source)
{
    auto const read = read_adt(make_adt(source), Expansion::wotlk, 0, kinds);
    return read ? std::string{} : read.error();
}

} // namespace

BOOST_AUTO_TEST_SUITE(world_files)

BOOST_AUTO_TEST_CASE(any_bytes)
{
    auto const read = [](std::span<const std::uint8_t> bytes) { return read_adt(bytes, Expansion::wotlk, 0, kinds); };
    auto source = all_of(12);
    source.old_water[255][0].levels.fill(1);
    source.new_water = {{.chunk = 255, .levels = std::vector<float>(81, 2.0F)}};
    source.buildings = {{1, 2, 3, 4, 5, 6}};
    auto const adt = make_adt(source);
    auto const wdt = make_wdt({{1, 2}});
    BOOST_TEST(read(adt).has_value());
    BOOST_TEST_REQUIRE(read_wdt(wdt).has_value());
    BOOST_TEST(read_wdt(wdt)->tiles.test(66));
    for (std::size_t size = 0; size < adt.size(); size += 97)
        BOOST_TEST(!read(std::span{adt}.first(size)).has_value());
    for (std::size_t size = 0; size < wdt.size(); size += 97)
        BOOST_TEST(!read_wdt(std::span{wdt}.first(size)).has_value());
    auto const plain = make_adt(all_of(12));
    auto other = plain; // the second word of the first chunk: its column
    other[12 + 8 + 4] = 16;
    BOOST_TEST(!read(other).has_value());
    other = plain;
    other[12 + 8 + 0x15] = 0xFF; // where its heights are
    BOOST_TEST(read(other).error().contains("the ground of a chunk"));
    // Any byte wrong: refused or read, never out of them.
    std::uint32_t seed = 7;
    for (int i = 0; i < 300; ++i)
    {
        auto broken = adt;
        for (int k = 0; k < 8; ++k)
        {
            seed = seed * 1664525 + 1013904223;
            auto const reach = k % 2 == 0 ? std::size_t{4000} : broken.size();
            broken[(seed >> 8) % reach] = static_cast<std::uint8_t>(seed >> 3);
        }
        static_cast<void>(read(broken));
    }
}

BOOST_AUTO_TEST_CASE(the_ground)
{
    auto source = all_of(12);
    source.bases[17] = 100;
    for (std::size_t h = 0; h < terrain::height_count; ++h)
        source.heights[17][h] = static_cast<float>(h);
    source.holes[18] = 0x8001;
    source.areas[19] = 1176461312; // as the client has it
    auto const read = good(source);
    BOOST_TEST(read.tile.heights[17][0] == 100.0F);
    BOOST_TEST(read.tile.heights[17][144] == 244.0F);
    BOOST_TEST(read.tile.heights[16][3] == 0.0F);
    BOOST_TEST(read.tile.holes[18] == 0x8001U);
    BOOST_TEST(read.tile.holes[17] == 0U);
    BOOST_TEST(read.areas[19] == 1176461312U);
    BOOST_TEST(read.areas[18] == 12U);
    BOOST_TEST(read.tile.water.empty());
    source.heights[17][5] = std::numeric_limits<float>::quiet_NaN();
    BOOST_TEST(bad(source).contains("the ground of a chunk"));
}

BOOST_AUTO_TEST_CASE(the_water_of_the_chunks)
{
    AdtSource source;
    source.old_water[4][1].levels.fill(0);  // the ocean
    auto& river = source.old_water[4][0];
    river.levels.fill(-9999); // where no square shows it, anything
    river.squares = 1ULL << 10; // the second row, the third column
    river.levels[1 * 9 + 2] = 5;
    river.levels[1 * 9 + 3] = 6;
    river.levels[2 * 9 + 2] = 7;
    river.levels[2 * 9 + 3] = 8;
    source.old_water[2][2].levels.fill(30);
    source.old_water[2][3].squares = 0; // nowhere
    for (auto const& [e, map, lava] : {std::tuple{Expansion::classic, 0U, 3U}, {Expansion::tbc, 530U, 3U}, {Expansion::wotlk, 0U, 3U}, {Expansion::wotlk, 530U, 15U}})
    {
        auto const read = good(source, e, map);
        auto const& water = read.tile.water;
        BOOST_TEST_REQUIRE(water.size() == 3U);
        BOOST_TEST(water[0].chunk == 2U);
        BOOST_TEST((water[0].kind == Liquid::magma));
        BOOST_TEST(water[0].type == lava);
        BOOST_TEST(water[0].level == 30.0F);
        BOOST_TEST(water[0].levels.empty());
        BOOST_TEST(water[1].chunk == 4U);
        BOOST_TEST((water[1].kind == Liquid::water));
        BOOST_TEST(water[1].type == 1U);
        BOOST_TEST(water[1].level == 5.0F);
        BOOST_TEST_REQUIRE(water[1].levels.size() == 81U);
        BOOST_TEST(water[1].levels[0] == 5.0F);
        BOOST_TEST(water[1].levels[2 * 9 + 3] == 8.0F);
        BOOST_TEST((water[2].kind == Liquid::ocean));
        BOOST_TEST(water[2].type == 2U);
        BOOST_TEST(water[2].squares == ~0ULL);
    }
}

BOOST_AUTO_TEST_CASE(the_water_of_the_tile)
{
    AdtSource source;
    source.old_water[9][0].levels.fill(1); // both in a chunk: that of the chunk first
    source.new_water = {
        {.chunk = 3, .type = 2, .shape = 2, .least = -1, .greatest = 7, .levels = std::vector<float>(81, 9.0F)}, // the ocean: flat, its data are not levels
        {.chunk = 3, .type = 5, .column = 6, .row = 1, .columns = 2, .rows = 1, .squares = 0b10, .levels = {9, 1, 2, 9, 3, 4}},
        {.chunk = 9, .type = 21, .levels = std::vector<float>(81, 4.0F)},
        {.chunk = 200, .type = 1, .least = 8}, // no data: flat
        {.chunk = 201, .type = 1, .columns = 3, .rows = 3, .squares = 0},
    };
    auto const read = good(source);
    auto const& water = read.tile.water;
    BOOST_TEST_REQUIRE(water.size() == 5U);
    BOOST_TEST((water[0].kind == Liquid::ocean));
    BOOST_TEST(water[0].level == -1.0F);
    BOOST_TEST(water[0].squares == ~0ULL);
    BOOST_TEST(water[1].type == 5U);
    BOOST_TEST(water[1].column == 6U);
    BOOST_TEST(water[1].row == 1U);
    BOOST_TEST(water[1].columns == 2U);
    BOOST_TEST(water[1].rows == 1U);
    BOOST_TEST(water[1].squares == 2U);
    BOOST_TEST(water[1].level == 1.0F);
    BOOST_TEST(water[1].levels == (std::vector<float>{1, 1, 2, 1, 3, 4}), boost::test_tools::per_element());
    BOOST_TEST(water[2].chunk == 9U);
    BOOST_TEST(water[2].type == 1U);
    BOOST_TEST(water[3].chunk == 9U);
    BOOST_TEST((water[3].kind == Liquid::slime));
    BOOST_TEST(water[3].level == 4.0F);
    BOOST_TEST(water[3].levels.empty());
    BOOST_TEST(water[4].level == 8.0F);

    BOOST_TEST(good(source, Expansion::tbc).tile.water.size() == 1U); // it has no such table

    source.new_water = {{.chunk = 3, .type = 77}};
    BOOST_TEST(bad(source).contains("LiquidType has not: 77"));
    source.new_water = {{.chunk = 3, .column = 1}};
    BOOST_TEST(bad(source).contains("its water"));
    source.new_water = {{.chunk = 3, .least = std::numeric_limits<float>::infinity()}};
    BOOST_TEST(bad(source).contains("the level of a water"));
}

// The file's x goes from the west to the east, its z from the north to the south; the world's y and x the other way.
BOOST_AUTO_TEST_CASE(where_the_buildings_are)
{
    AdtSource source;
    source.buildings = {{17000, -5, 26000, 17100, 40, 26500}};
    auto const read = good(source);
    BOOST_TEST_REQUIRE(read.placed.size() == 1U);
    auto const& box = read.placed[0].box;
    BOOST_TEST(std::abs(box.min[0] - (17066.667F - 26500)) < 0.01F);
    BOOST_TEST(std::abs(box.max[0] - (17066.667F - 26000)) < 0.01F);
    BOOST_TEST(std::abs(box.min[1] - (17066.667F - 17100)) < 0.01F);
    BOOST_TEST(std::abs(box.max[1] - (17066.667F - 17000)) < 0.01F);
    BOOST_TEST(box.min[2] == -5.0F);
    BOOST_TEST(box.max[2] == 40.0F);
}

BOOST_AUTO_TEST_CASE(what_stands_there)
{
    auto source = all_of(12);
    source.buildings = {{.box = {1, 2, 3, 4, 5, 6}, .model = "World\\Inn.wmo", .where = {17000, 60, 26000}, .degrees = {1, 2, 3}, .set = 4, .name_set = 5},
        {.model = "World\\Mill.wmo"}};
    source.objects = {{.model = "World\\Crate.mdx", .where = {17100, 70, 26100}, .degrees = {0, 90, 0}, .scale = 512}};
    for (auto const e : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
    {
        auto const all = good(source, e).placed;
        BOOST_TEST_REQUIRE(all.size() == 3U);
        BOOST_TEST(all[0].building);
        BOOST_TEST(all[0].model == "World\\Inn.wmo");
        BOOST_TEST(std::abs(all[0].where[0] - (17066.667F - 26000)) < 0.01F);
        BOOST_TEST(std::abs(all[0].where[1] - (17066.667F - 17000)) < 0.01F);
        BOOST_TEST(all[0].where[2] == 60.0F);
        BOOST_TEST((all[0].degrees == std::array{1.0F, 2.0F, 3.0F}));
        BOOST_TEST(all[0].set == 4U);
        BOOST_TEST(all[0].name_set == 5U);
        BOOST_TEST(all[0].scale == 1.0F);
        BOOST_TEST(all[1].model == "World\\Mill.wmo");
        BOOST_TEST(!all[2].building);
        BOOST_TEST(all[2].model == "World\\Crate.mdx");
        BOOST_TEST(all[2].scale == 0.5F);
        BOOST_TEST(all[2].where[2] == 70.0F);
    }
    source.objects[0].scale = 0;
    BOOST_TEST(bad(source).contains("the place of an object"));
    source.objects[0].scale = 1;
    source.objects[0].model.clear();
    BOOST_TEST(bad(source).contains("the place of an object"));
    source.objects.clear();
    source.buildings[1].where[0] = std::numeric_limits<float>::quiet_NaN();
    BOOST_TEST(bad(source).contains("the place of a building"));

    // The one building of a map without tiles: its places are the world's own.
    auto const jail = read_wdt(make_wdt({}, {{.model = "World\\Jail.wmo", .where = {3, 4, 5}}}));
    BOOST_TEST_REQUIRE(jail.has_value());
    BOOST_TEST(jail->one_building);
    BOOST_TEST_REQUIRE(jail->placed.size() == 1U);
    BOOST_TEST(jail->placed[0].model == "World\\Jail.wmo");
    BOOST_TEST((jail->placed[0].where == std::array{-5.0F, -3.0F, 4.0F}));
}

BOOST_AUTO_TEST_SUITE_END()
