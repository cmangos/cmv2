// SPDX-License-Identifier: MIT
// The buildings and the objects of a whole client, by the program's own way, to what a server answers.
#include "extract/terrain/Terrain.h"
#include "extract/terrain/tests/ModelFixture.h"
#include "extract/tests/Bench.h"
#include "terrain/Terrains.h"

#include <boost/test/unit_test.hpp>

#include <cmath>

using namespace cm;
using namespace cm::extract;
using namespace cm::extract::test;

namespace
{

// The tile (49, 32): x from -9066.67 down, y from 0 down. In the file, z and x from its middle.
constexpr float corner_x = 17 * -1600.0F / 3;
constexpr float middle = 51200.0F / 3;

GroupSource floor(float side, float z, std::uint32_t number)
{
    return {.box = {{-side, -side, z}, {side, side, z + 5}},
        .number = number,
        .vertices = {{-side, -side, z}, {side, -side, z}, {side, side, z}, {-side, side, z}},
        .triangles = {{{0, 1, 2}, 0x20}, {{0, 2, 3}, 0x20}}};
}

// The inn of Goldshire: a floor at 1 (its group 500), another at 6 (501), and a table on this one, or a bed with the second of its sets of
// objects; a rock beside; the jail of the map 34 is an inn too.
Client village(Expansion e)
{
    auto client = world_client(e);
    TableSource rooms{e == Expansion::classic ? 80U : 112U};
    rooms.add({{0, 1}, {1, 77}, {2, 0}, {3, 501}, {10, 87}});
    rooms.add({{0, 2}, {1, 77}, {2, 3}, {3, 501}, {10, 9}});
    rooms.add({{0, 3}, {1, 77}, {2, 0}, {3, 500}, {10, 14}});         // of another map
    rooms.add({{0, 4}, {1, 77}, {2, 0}, {3, 0xFFFFFFFF}, {10, 9}}); // of all of it
    client.table("WMOAreaTable", rooms.bytes());

    client.put(client.world, "World\\wmo\\Inn.wmo", make_building({.groups = 2, .number = 77,
        .sets = {{{.model = "World\\Table.mdx", .where = {5, 0, 6}}, {.model = "World\\Table.mdx", .where = {5, 5, 6}}}, {{.model = "World\\Bed.MDX", .where = {-5, 0, 6}, .scale = 2}}}}));
    auto below = floor(10, 1, 500);
    below.pool = GroupSource::Pool{.corner = {0, 0, 0}, .levels = {3, 3, 3, 3}, .squares = {4}};
    client.put(client.world, "World\\wmo\\Inn_000.wmo", make_group(below));
    auto above = floor(10, 6, 501);
    above.objects = {0, 2}; // the second table is in no group: not there
    client.put(client.world, "World\\wmo\\Inn_001.wmo", make_group(above));
    auto const top = [&](float z) { return make_object(e, {{-1, -1, z}, {1, -1, z}, {1, 1, z}, {-1, 1, z}}, {0, 1, 2, 0, 2, 3}); };
    client.put(client.world, "World\\Table.m2", top(1));
    client.put(client.world, "World\\Bed.m2", top(0.5F));
    client.put(client.world, "World\\Rock.m2", top(3));
    client.put(client.world, "World\\Grass.m2", make_object(e, {}, {}));

    auto source = all_of(12);
    source.buildings = {{.model = "World\\wmo\\Inn.wmo", .where = {middle + 100, 50, middle - corner_x + 100}, .degrees = {0, 180, 0}},
        {.model = "WORLD\\WMO\\INN.WMO", .where = {middle + 100, 50, middle - corner_x + 200}, .degrees = {0, 270, 0}, .set = 1, .name_set = 3},
        {.box = {middle + 250, 0, middle - corner_x + 250, middle + 270, 40, middle - corner_x + 270}, .model = "World\\wmo\\Gone.wmo"}};
    source.objects = {{.model = "World\\Rock.mdx", .where = {middle + 300, 0, middle - corner_x + 300}, .scale = 2048}, {.model = "World\\Grass.mdx", .where = {middle, 0, middle - corner_x}},
        {.model = "World\\Lost.mdx", .where = {middle, 0, middle - corner_x}}};
    client.put(client.world, std::string{east_tile}, make_adt(source));
    auto west = all_of(12);
    west.buildings = {source.buildings[0]}; // the same, on both of the tiles it is on
    client.put(client.world, std::string{west_tile}, make_adt(west));
    client.put(client.world, "World\\Maps\\StormwindJail\\StormwindJail.wdt", make_wdt({}, {{.model = "World\\wmo\\Inn.wmo", .where = {30, 40, 50}, .degrees = {0, 180, 0}}}));
    return client;
}

struct SceneryBench : Bench
{
    SceneryBench() { parts = {{extract::parts::terrain, make_terrain}}; }
};

} // namespace

BOOST_AUTO_TEST_SUITE(scenery_part)

BOOST_AUTO_TEST_CASE(from_the_client_to_the_answer)
{
    for (auto const e : all_versions)
        BOOST_TEST_CONTEXT(link::to_string(e))
        {
            SceneryBench b;
            b.write(village(e));
            auto const done = b.good();
            auto const notes = joined(done.notes);
            says(notes, "1 buildings could not be read, where they stand nothing is known: \"world\\\\wmo\\\\gone.wmo\"");
            says(notes, "1 objects could not be read, one passes through them: \"world\\\\lost.m2\"");
            auto const all = terrain::Terrains::open(b.dir / "out", e);
            BOOST_TEST(joined(all.said()) == "");
            BOOST_TEST_REQUIRE(all.map(0)->scenery() != nullptr);
            BOOST_TEST(all.map(0)->scenery()->placements() == 7U); // two inns, a table in each, a bed in one, what is gone, the rock
            auto const height = [&](float x, float y, float z) {
                auto const place = all.at(0, x, y, z);
                BOOST_TEST((place.ground == terrain::Ground::known));
                return std::round(place.height * 100) / 100;
            };
            constexpr float x = corner_x - 100;
            constexpr float y = -100;
            BOOST_TEST(height(x, y, 52) == 51.0F);
            BOOST_TEST(height(x, y, 57) == 56.0F);
            BOOST_TEST(height(x + 5, y, 60) == 57.0F); // the table
            BOOST_TEST(height(x + 5, y + 5, 60) == 56.0F);
            BOOST_TEST(height(x - 5, y, 60) == 56.0F); // no bed
            BOOST_TEST(all.at(0, x, y, 57).area == 87U);
            BOOST_TEST(all.at(0, x, y, 57).zone == 12U);
            BOOST_TEST(all.at(0, x, y, 52).area == 12U);
            // A quarter of a turn more: its x goes to our y.
            constexpr float x2 = corner_x - 200;
            BOOST_TEST(height(x2, y + 5, 60) == 57.0F);
            BOOST_TEST(height(x2, y - 5, 60) == 57.0F); // its bed, twice as high
            BOOST_TEST(height(x2, y - 6.8F, 60) == 57.0F);
            BOOST_TEST(all.at(0, x2, y, 57).area == 9U);
            BOOST_TEST(all.at(0, x2, y, 57).zone == 12U);
            BOOST_TEST((all.at(0, corner_x - 260, -260, 20).ground == terrain::Ground::building));
            BOOST_TEST(height(corner_x - 301.5F, -300, 20) == 6.0F); // the rock
            BOOST_TEST(height(corner_x - 303, -300, 20) == 0.0F);
            auto const pool = all.at(0, x + 2, y + 2, 51).water;
            BOOST_TEST_REQUIRE(pool.has_value());
            BOOST_TEST(pool->level == 53.0F);
            BOOST_TEST(pool->type == (e == Expansion::wotlk ? 13U : 1U));
            BOOST_TEST(!all.sees(0, {x, y, 52}, {x, y, 58}));
            BOOST_TEST(all.sees(0, {x + 5, y, 56.5}, {x + 5, y, 60}));
            // The map that is one building: its place is the world's.
            auto const jail = all.at(34, -50, -30, 47);
            BOOST_TEST(jail.height == 46.0F);
            BOOST_TEST(jail.area == 717U);

            BOOST_TEST(b.good().up_to_date);
        }
}

// A group the client keeps everybody out of (0x80): nobody stands on its floor, nor is in its room, nor hides behind it. Its water is there.
BOOST_AUTO_TEST_CASE(a_room_that_nobody_enters)
{
    for (auto const e : all_versions)
        BOOST_TEST_CONTEXT(link::to_string(e))
        {
            SceneryBench b;
            auto client = village(e);
            client.put(client.patch, "World\\wmo\\Inn.wmo", make_building({.groups = 3, .number = 77}));
            auto shut = floor(10, 12, 501); // the number of the room under it, that has a name
            shut.flags = 0x80;
            shut.pool = GroupSource::Pool{.corner = {0, 0, 0}, .levels = {14, 14, 14, 14}, .squares = {4}};
            client.put(client.patch, "World\\wmo\\Inn_002.wmo", make_group(shut));
            client.put(client.patch, "World\\wmo\\Inn_001.wmo", make_group(floor(10, 6, 499)));
            b.write(client);
            static_cast<void>(b.good());
            auto const all = terrain::Terrains::open(b.dir / "out", e);
            constexpr float x = corner_x - 100;
            constexpr float y = -100;
            auto const there = all.at(0, x + 2, y + 2, 63); // over it: it is at 62
            BOOST_TEST(there.height == 56.0F);
            BOOST_TEST(there.area == 12U); // not 87
            BOOST_TEST_REQUIRE(there.water.has_value());
            BOOST_TEST(there.water->level == 64.0F);
            BOOST_TEST(all.sees(0, {x, y, 57}, {x, y, 65}));
            BOOST_TEST(!all.sees(0, {x, y, 52}, {x, y, 65}));
        }
}

// Cut before the scenery is whole, it is made again, and the ground is not.
BOOST_AUTO_TEST_CASE(cut_then_taken_up_again)
{
    SceneryBench once;
    once.write(village(Expansion::tbc));
    static_cast<void>(once.good());
    SceneryBench b;
    b.write(village(Expansion::tbc));
    int left = 6; // the three tiles, some models
    b.options.stop = [&] { return left-- <= 0; };
    says(b.bad(), "the next run goes on");
    b.options.stop = {};
    BOOST_TEST(b.good().taken_back == 3U);
    for (auto const* const file : {"terrain/models.cmm", "terrain/0.cmp", "terrain/0.cmt", "terrain/34.cmp"})
        BOOST_TEST((text_of(once.made(Expansion::tbc) / file) == text_of(b.made(Expansion::tbc) / file)), file);
}

BOOST_AUTO_TEST_CASE(a_damaged_model_stops_nothing)
{
    SceneryBench b;
    auto client = village(Expansion::wotlk);
    auto inn = make_group(floor(10, 6, 501));
    inn.resize(120);
    client.put(client.patch, "World\\wmo\\Inn_001.wmo", inn);
    client.put(client.patch, "World\\Rock.m2", Bytes(20));
    b.write(client);
    auto const notes = joined(b.good().notes);
    says(notes, "2 buildings could not be read");
    says(notes, "inn_001.wmo: damaged");
    says(notes, "2 objects could not be read");
    says(notes, "rock.m2");
    auto const all = terrain::Terrains::open(b.dir / "out", Expansion::wotlk);
    BOOST_TEST(all.maps() == 3U);
    BOOST_TEST((all.at(34, -50, -30, 47).ground == terrain::Ground::none));
}

BOOST_AUTO_TEST_SUITE_END()
