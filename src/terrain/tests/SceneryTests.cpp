// SPDX-License-Identifier: MIT
// Small models made here, where they stand, and the two questions: what is under this point, what is between these two.
#include "terrain/SceneryFile.h"
#include "terrain/Terrain.h"
#include "terrain/TerrainFile.h"

#include <boost/test/unit_test.hpp>
#include <zlib.h>

#include <cmath>
#include <numbers>
#include <random>

using namespace cm;
using link::Expansion;
using namespace cm::terrain;

namespace
{

using Bytes = std::vector<std::uint8_t>;
using Corner = std::array<float, 3>;
constexpr auto tbc = Expansion::tbc;

// Two triangles; it faces where its corners turn to the left.
void add_square(ModelSource::Group& to, Corner const& a, Corner const& b, Corner const& c, Corner const& d, bool glass = false)
{
    auto const first = static_cast<std::uint16_t>(to.vertices.size());
    to.vertices.insert(to.vertices.end(), {a, b, c, d});
    auto const corner = [&](int i) { return static_cast<std::uint16_t>(first + i); };
    to.triangles.push_back({{corner(0), corner(1), corner(2)}, glass});
    to.triangles.push_back({{corner(0), corner(2), corner(3)}, glass});
}
void add_floor(ModelSource::Group& to, float side, float z)
{
    add_square(to, {-side, -side, z}, {side, -side, z}, {side, side, z}, {-side, side, z});
}
void add_ceiling(ModelSource::Group& to, float side, float z)
{
    add_square(to, {-side, side, z}, {side, side, z}, {side, -side, z}, {-side, -side, z});
}

// A house of two floors, 20 yards wide: the ground floor at 0 (its group 0), the first at 5 (its group 1), 3 inches thick, under a roof at 10;
// a wall across it at x = 4, from the ground to the first floor, and a grid at x = -4.
ModelSource house()
{
    ModelSource out;
    out.building = true;
    out.groups.resize(2);
    auto& ground = out.groups[0];
    ground.box = {{-10, -10, 0}, {10, 10, 5}};
    add_floor(ground, 10, 0);
    add_ceiling(ground, 10, 4.9F);
    add_square(ground, {4, -10, 0}, {4, 10, 0}, {4, 10, 4.9F}, {4, -10, 4.9F});
    add_square(ground, {-4, -10, 0}, {-4, 10, 0}, {-4, 10, 4.9F}, {-4, -10, 4.9F}, true);
    auto& above = out.groups[1];
    above.box = {{-10, -10, 5}, {10, 10, 10}};
    add_floor(above, 10, 5);
    add_ceiling(above, 10, 10);
    add_floor(above, 10, 10.1F);
    return out;
}
// A crate of 2 yards, open below.
ModelSource crate()
{
    ModelSource out;
    auto& group = out.groups.emplace_back();
    add_floor(group, 1, 2);
    add_square(group, {1, -1, 0}, {1, 1, 0}, {1, 1, 2}, {1, -1, 2}, true);
    return out;
}

std::array<float, 4> about_z(double degrees)
{
    auto const half = degrees * std::numbers::pi / 360;
    return {0, 0, static_cast<float>(std::sin(half)), static_cast<float>(std::cos(half))};
}

struct Village
{
    std::vector<ModelSource> models;
    std::vector<Placement> placements{};
    std::vector<RoomArea> areas{};

    Placement& stand(std::uint32_t model, Corner const& where, double degrees = 0, float scale = 1)
    {
        Placement one{.where = where, .turned = about_z(degrees), .scale = scale, .box = {}, .model = model};
        if (model != unknown)
            one.box = box_of(one, models.at(model).box().value());
        return placements.emplace_back(one);
    }
    [[nodiscard]] Bytes models_file() const
    {
        std::vector<Bytes> all;
        for (auto const& model : models)
            all.push_back(encode(model));
        return models_bytes(tbc, std::move(all));
    }
    [[nodiscard]] Scenery scenery() const
    {
        auto const file = models_file();
        auto read = Models::parse(file, tbc);
        BOOST_TEST_REQUIRE(read.has_value(), (read ? "" : read.error()));
        auto out = Scenery::parse(scenery_bytes(tbc, 0, print_of(file), placements, areas), tbc, 0, std::make_shared<Models const>(std::move(*read)));
        BOOST_TEST_REQUIRE(out.has_value(), (out ? "" : out.error()));
        return std::move(*out);
    }
};

// The tile (32, 32), from the middle of the world down: x and y from 0 to -533.
Tile flat(float height)
{
    Tile out;
    out.areas.fill(12);
    out.heights.resize(chunk_count);
    for (auto& chunk : out.heights)
        chunk.fill(height);
    return out;
}
Terrain terrain_of(TerrainFile const& file, Village const& village)
{
    auto read = Terrain::parse(file.bytes({{12, 12}}), tbc, 0);
    BOOST_TEST_REQUIRE(read.has_value(), (read ? "" : read.error()));
    read->set_scenery(village.scenery());
    return std::move(*read);
}
Terrain terrain_of(Tile const& tile, Village const& village)
{
    TerrainFile file{tbc, 0};
    file.tile(32, 32, encode(tile));
    return terrain_of(file, village);
}

void is_near(double a, double b, double by = 0.002)
{
    BOOST_TEST(std::abs(a - b) <= by, a << " is not " << b);
}

} // namespace

BOOST_AUTO_TEST_SUITE(scenery)

BOOST_AUTO_TEST_CASE(the_floors_of_a_house)
{
    Village village{{house(), crate()}};
    village.stand(0, {-100, -100, 20}).areas = 0;
    village.areas = {{0, 0}, {87, 12}};
    village.stand(1, {-105, -105, 25}); // on its first floor
    auto const terrain = terrain_of(flat(18), village);
    auto const at = [&](float x, float y, float z) { return terrain.at(x, y, z); };

    auto const ground = at(-100, -98, 20.001F);
    BOOST_TEST((ground.ground == Ground::known));
    is_near(ground.height, 20);
    BOOST_TEST(ground.building);
    BOOST_TEST(ground.area == 12U); // that room has none of its own
    auto const first = at(-100, -98, 25);
    is_near(first.height, 25);
    BOOST_TEST(first.area == 87U);
    BOOST_TEST(first.zone == 12U);
    BOOST_TEST(first.subzone() == 87U);
    is_near(at(-100, -98, 24.95F).height, 25); // a foot a little under it
    is_near(at(-100, -98, 24.5F).height, 20);
    is_near(at(-100, -98, 60).height, 30.1);  // its roof
    // On the crate, still in the house.
    auto const box = at(-105, -105, 27);
    is_near(box.height, 27);
    BOOST_TEST(box.building);
    BOOST_TEST(box.area == 87U);
    // Beside the house, under it.
    is_near(at(-111, -100, 20).height, 18);
    BOOST_TEST(!at(-111, -100, 20).building);
    BOOST_TEST(at(-111, -100, 20).area == 12U);
    is_near(at(-100, -98, 18).height, 18);
    BOOST_TEST(!at(-100, -98, 18).building);
    // On the very line between two triangles, and at the edge.
    is_near(at(-100, -100, 21).height, 20);
    is_near(at(-95, -95, 21).height, 20);
    // Out of the tiles, a building stands all the same.
    village.stand(0, {300, 300, 5});
    is_near(terrain_of(flat(18), village).at(300, 302, 7).height, 5);
    BOOST_TEST((at(300, 302, 7).ground == Ground::none));
}

// A wall the client never draws is told from the others in the file, whatever else is said of it; the answers are the same.
BOOST_AUTO_TEST_CASE(a_wall_never_drawn)
{
    auto const drawn = house();
    auto hidden = drawn;
    for (auto& group : hidden.groups)
        for (auto& triangle : group.triangles)
            triangle.never_drawn = true;
    auto const bytes = encode(drawn);
    auto const others = encode(hidden);
    BOOST_TEST_REQUIRE(bytes.size() == others.size());
    auto const triangles = Model{bytes.data()}.triangles();
    auto const first = static_cast<std::size_t>(Model{bytes.data()}.group_at(0) - bytes.data()) - triangles * triangle_size;
    int grids = 0;
    int above = 0;
    for (std::size_t t = 0; t < triangles; ++t)
    {
        auto const its = load<std::uint16_t>(bytes.data() + first + t * triangle_size + 6);
        BOOST_TEST((its & never_drawn) == 0);
        BOOST_TEST(load<std::uint16_t>(others.data() + first + t * triangle_size + 6) == (its | never_drawn));
        grids += (its & see_through) != 0 ? 1 : 0;
        above += (its & group_bits) == 1 ? 1 : 0;
    }
    BOOST_TEST(grids == 2);
    BOOST_TEST(above == 6);
    Village village{{drawn}};
    village.stand(0, {-100, -100, 20});
    auto const one = terrain_of(flat(0), village);
    village.models[0] = hidden;
    auto const other = terrain_of(flat(0), village);
    for (auto const* const terrain : {&one, &other})
    {
        is_near(terrain->at(-100, -98, 25).height, 25);
        BOOST_TEST(!terrain->sees({-99, -100, 22}, {-92, -95, 22}));
        BOOST_TEST(terrain->sees({-99, -100, 22}, {-108, -95, 22}));
    }
}

BOOST_AUTO_TEST_CASE(turned_and_of_another_size)
{
    // A ramp of 10 yards along its x, up to 5; 4 wide.
    ModelSource ramp;
    ramp.building = true;
    ramp.groups.resize(1);
    add_square(ramp.groups[0], {0, -2, 0}, {10, -2, 5}, {10, 2, 5}, {0, 2, 0});
    Village village{{ramp}};
    village.stand(0, {-200, -200, 50}, 90, 2); // to the west, twice as large
    auto const terrain = terrain_of(flat(0), village);
    is_near(terrain.at(-200, -190, 70).height, 55);
    is_near(terrain.at(-203, -181, 70).height, 59.5);
    is_near(terrain.at(-205, -190, 70).height, 0);
    is_near(terrain.at(-190, -200, 70).height, 0);
}

BOOST_AUTO_TEST_CASE(a_cellar_under_a_hole)
{
    Village village{{house()}};
    village.stand(0, {-6, -6, -12});
    auto tile = flat(0);
    tile.holes[0] = 1;
    auto const terrain = terrain_of(tile, village);
    is_near(terrain.at(-6, -6, 1).height, -1.9);  // the hole is open down to its roof
    is_near(terrain.at(-6, -6, -7).height, -7);
    BOOST_TEST((terrain.at(-6, -6, -7).ground == Ground::known));
    is_near(terrain.at(-12, -6, -7).height, -7);  // where the ground is whole, under it
    is_near(terrain.at(-12, -6, 0).height, 0);    // and on it
    BOOST_TEST(!terrain.at(-12, -6, 0).building);
    BOOST_TEST((terrain.at(-6, -6, -30).ground == Ground::hole));
    is_near(terrain.at(-12, -6, -30).height, 0); // under everything: the ground of the terrain, as without any building
}

BOOST_AUTO_TEST_CASE(a_building_nobody_could_read)
{
    Village village{{house()}};
    auto& lost = village.stand(unknown, {-100, -100, 0});
    lost.box = {{-120, -120, 0}, {-80, -80, 30}};
    village.stand(0, {-100, -100, 40});
    auto const terrain = terrain_of(flat(10), village);
    auto const inside = terrain.at(-100, -98, 20);
    BOOST_TEST((inside.ground == Ground::building));
    BOOST_TEST(inside.height == 10.0F);
    BOOST_TEST((terrain.at(-100, -98, 35).ground == Ground::building)); // over it: its roof
    BOOST_TEST((terrain.at(-100, -98, 10).ground == Ground::known));    // on the ground itself
    BOOST_TEST((terrain.at(-70, -98, 20).ground == Ground::known));
    is_near(terrain.at(-100, -98, 41).height, 40); // over a floor that is known
    BOOST_TEST(terrain.sees({-100, -98, 20}, {-70, -98, 20}));
}

BOOST_AUTO_TEST_CASE(a_map_that_is_one_building)
{
    auto open_above = house();
    open_above.groups[0].flags = 0x2000;
    open_above.groups[1].flags = 0x8;
    Village village{{open_above}};
    village.stand(0, {5, 7, 0}).areas = 0;
    village.areas = {{0, 0}, {2717, 2717}};
    auto const terrain = terrain_of(TerrainFile{tbc, 0, 717, true}, village);
    auto const ground = terrain.at(5, 8, 1);
    is_near(ground.height, 0);
    BOOST_TEST(ground.zone == 717U);
    BOOST_TEST(ground.building);
    BOOST_TEST(terrain.at(5, 8, 6).zone == 2717U);
    BOOST_TEST(ground.room.value() == 0x2000U);
    BOOST_TEST(terrain.at(5, 8, 6).room.value() == 0x8U);
    auto const out = terrain.at(50, 8, 1);
    BOOST_TEST((out.ground == Ground::none));
    BOOST_TEST(!out.building);
    BOOST_TEST(!out.room.has_value());
}

BOOST_AUTO_TEST_CASE(waters)
{
    auto pool = house();
    // Two squares by one, the second alone has it; from 3 to 4 along x.
    pool.groups[0].water = ModelSource::Water{.kind = Liquid::magma, .type = 19, .columns = 2, .rows = 1, .x = -4, .y = -2, .levels = {9, 3, 4, 9, 3, 4}, .squares = {false, true}};
    auto cave = house();
    cave.groups[1].water = ModelSource::Water{.kind = Liquid::water, .type = 1, .everywhere = true, .level = 10};
    Village village{{pool, cave}};
    village.stand(0, {-100, -100, 20});
    village.stand(1, {-200, -200, 20});
    auto tile = flat(18);
    for (std::uint8_t chunk = 0; chunk < 255; ++chunk)
        tile.water.push_back({.chunk = chunk, .type = 1, .level = 21});
    auto const terrain = terrain_of(tile, village);
    constexpr auto side = static_cast<float>(pool_square);
    auto const lava = terrain.at(-100 - 4 + side * 1.5F, -101, 20).water;
    BOOST_TEST_REQUIRE(lava.has_value());
    BOOST_TEST((lava->kind == Liquid::magma));
    BOOST_TEST(lava->type == 19U);
    is_near(lava->level, 23.5);
    is_near(lava->above, 3.5);
    is_near(lava->depth.value(), 3.5);
    auto const over = terrain.at(-100 - 4 + side * 1.5F, -101, 24).water; // still in its room
    BOOST_TEST_REQUIRE(over.has_value());
    is_near(over->above, -0.5);
    // The first square shows none, nor does what is beside: the lake of the terrain goes on there.
    for (auto const& [x, y] : {std::pair{-104 + side * 0.5F, -101.0F}, {-104 + side * 1.5F, -96.0F}, {-104 + side * 2.5F, -101.0F}})
    {
        auto const lake = terrain.at(x, y, 20).water;
        BOOST_TEST_REQUIRE(lake.has_value());
        is_near(lake->level, 21);
        is_near(lake->depth.value(), 1); // on the floor of the house
    }
    BOOST_TEST(!terrain.at(-100, -101, 25).water.has_value()); // up on the first floor, the lake is under it
    auto const drowned = terrain.at(-200, -200, 27).water;
    BOOST_TEST_REQUIRE(drowned.has_value());
    is_near(drowned->above, 3);
}

BOOST_AUTO_TEST_CASE(what_one_sees)
{
    Village village{{house(), crate()}};
    village.stand(0, {-100, -100, 20});
    village.stand(1, {-60, -100, 0}, 0, 5); // 10 yards high
    auto const terrain = terrain_of(flat(0), village);
    auto const sees = [&](Vec const& a, Vec const& b) {
        BOOST_TEST(terrain.sees(a, b) == terrain.sees(b, a));
        return terrain.sees(a, b);
    };
    BOOST_TEST(sees({-99, -100, 22}, {-97, -95, 22}));       // in a room
    BOOST_TEST(!sees({-99, -100, 22}, {-92, -95, 22}));      // the wall is between, from either side
    BOOST_TEST(sees({-99, -100, 22}, {-108, -95, 22}));      // but a grid
    BOOST_TEST(!sees({-99, -100, 22}, {-99, -99, 27}));      // the floor
    BOOST_TEST(!sees({-99, -100, 28}, {-99, -99, 38}));      // the roof
    BOOST_TEST(sees({-89, -100, 28}, {-89, -120, 28}));      // beside the house
    BOOST_TEST(sees({-50, -100, 5}, {-70, -100, 5}));        // past an object
    BOOST_TEST(sees({-99, -100, 22}, {-99, -100, 22}));      // where one is
    BOOST_TEST(!sees({-99, -100, 22}, {-99, -100, -5}));     // the ground of the terrain is between too
    auto const nan = std::numeric_limits<double>::quiet_NaN();
    BOOST_TEST(sees({nan, 0, 0}, {-99, -99, 38}));
    BOOST_TEST(sees({-99, -99, 38}, {1e30, 1e30, 1e30}));
}

BOOST_AUTO_TEST_CASE(over_the_hills)
{
    constexpr double square = 1600.0 / 3 / 128;
    auto tile = flat(10);
    tile.heights[17].fill(40); // a hill: the chunk of the second row and column
    tile.holes[20] = 0xFFFF;   // the second row, the fifth column
    Village const nothing{{house()}};
    auto const terrain = terrain_of(tile, nothing);
    auto const sees = [&](double row, double column, double z, double row_2, double column_2, double z_2) {
        Vec const a{-row * square, -column * square, z};
        Vec const b{-row_2 * square, -column_2 * square, z_2};
        BOOST_TEST(terrain.sees(a, b) == terrain.sees(b, a));
        return terrain.sees(a, b);
    };
    BOOST_TEST(sees(4, 4, 12, 4, 30, 12));       // on the plain
    BOOST_TEST(!sees(12, 4, 12, 12, 24, 12));    // across the hill
    BOOST_TEST(sees(12, 4, 42, 12, 24, 42));     // over it
    BOOST_TEST(!sees(12, 4, 12, 12, 12, 42));    // up to its top, from too near
    BOOST_TEST(sees(12, 12, 42, 40, 12, 42));    // from its top
    BOOST_TEST(!sees(4, 4, 12, 20, 20, 12));     // by its corners
    BOOST_TEST(!sees(4, 4, 12, 4, 4, 8));        // through the ground
    BOOST_TEST(sees(4, 4, 8, 4, 30, 8));         // both under it: a cave
    BOOST_TEST(!sees(12, 34, 12, 12, 28, 8));    // down, but beside the hole
    BOOST_TEST(sees(12, 34, 12, 12, 34.5, 8));   // in it
    BOOST_TEST(sees(12, 34, 12, 12, 34, 8));     // straight down
    BOOST_TEST(sees(12, 30, 12, 12, 42, 8));     // from beside it, through it, to under the ground on its other side
    BOOST_TEST(sees(-20, 4, 12, 4, 4, 12));      // from where there is no tile
}

// Any triangles, turned in any way, against all of them looked at one by one in the yards of the world.
BOOST_AUTO_TEST_CASE(as_all_of_them_one_by_one)
{
    std::mt19937 draw{11};
    auto const any = [&](double from, double to) { return std::uniform_real_distribution<double>{from, to}(draw); };
    auto const corner = [&](double reach) { return Corner{static_cast<float>(any(-reach, reach)), static_cast<float>(any(-reach, reach)), static_cast<float>(any(-reach, reach))}; };
    Village village{{}};
    for (int m = 0; m < 12; ++m)
    {
        auto& model = village.models.emplace_back();
        model.building = m % 3 != 0;
        model.groups.resize(2);
        for (int t = 0; t < 40 + m * 30; ++t)
        {
            auto& group = model.groups[static_cast<std::size_t>(t % 2)];
            auto const middle = corner(20);
            auto const first = static_cast<std::uint16_t>(group.vertices.size());
            for (int c = 0; c < 3; ++c)
            {
                auto const by = corner(4);
                group.vertices.push_back({middle[0] + by[0], middle[1] + by[1], middle[2] + by[2]});
            }
            group.triangles.push_back({{first, static_cast<std::uint16_t>(first + 1), static_cast<std::uint16_t>(first + 2)}, t % 5 == 0});
        }
    }
    struct World
    {
        std::array<Vec, 3> corners;
        bool building;
        bool wall;
    };
    std::vector<World> world;
    for (int p = 0; p < 60; ++p)
    {
        auto const which = static_cast<std::uint32_t>(p % 12);
        auto const scale = static_cast<float>(any(0.3, 2)); // drawn apart: each compiler has its own order for what a call is given
        auto& one = village.stand(which, {static_cast<float>(any(-100, 100)), static_cast<float>(any(-100, 100)), static_cast<float>(any(-20, 20))}, 0, scale);
        std::array<double, 4> turned{any(-1, 1), any(-1, 1), any(-1, 1), any(-1, 1)};
        auto const length = std::sqrt(turned[0] * turned[0] + turned[1] * turned[1] + turned[2] * turned[2] + turned[3] * turned[3]);
        for (std::size_t i = 0; i < 4; ++i)
            one.turned[i] = static_cast<float>(turned[i] /= length);
        auto const& model = village.models[which];
        one.box = box_of(one, model.box().value());
        for (auto const& group : model.groups)
            for (auto const& triangle : group.triangles)
            {
                World its{{}, model.building, model.building && !triangle.see_through};
                for (std::size_t c = 0; c < 3; ++c)
                {
                    auto const& at = group.vertices[triangle.corners[c]];
                    its.corners[c] = one.origin() + turn(turned, Vec{at[0], at[1], at[2]} * static_cast<double>(one.scale));
                }
                world.push_back(its);
            }
    }
    // Where a line crosses the plane of a triangle, if that is in it: on the same side of its three sides.
    auto const crossing = [](World const& t, Vec const& from, Vec const& along) -> std::optional<double> {
        auto const& [a, b, c] = t.corners;
        auto const normal = cross(b - a, c - a);
        auto const at = dot(normal, a - from) / dot(normal, along);
        auto const point = from + along * at;
        for (auto const& [one, two] : {std::pair{a, b}, {b, c}, {c, a}})
            if (dot(normal, cross(two - one, point - one)) < 0)
                return std::nullopt;
        return at;
    };
    auto const scenery = village.scenery();
    int floors = 0;
    int hidden = 0;
    constexpr int asked = 4000;
    for (int i = 0; i < asked; ++i)
    {
        Vec const from{any(-110, 110), any(-110, 110), any(-60, 60)};
        std::optional<double> height;
        std::optional<double> room;
        for (auto const& t : world)
        {
            if (!(cross(t.corners[1] - t.corners[0], t.corners[2] - t.corners[0]).z > 0))
                continue;
            auto const at = crossing(t, from, {0, 0, -1});
            if (!at || *at < 0)
                continue;
            height = std::max(height.value_or(-1e9), from.z - *at);
            if (t.building)
                room = std::max(room.value_or(-1e9), from.z - *at);
        }
        auto const below = scenery.below(from);
        BOOST_TEST(below.height.has_value() == height.has_value());
        BOOST_TEST(below.room.has_value() == room.has_value());
        if (height && below.height)
            is_near(*below.height, *height, 1e-3);
        if (room && below.room)
            is_near(below.room->height, *room, 1e-3);
        floors += height ? 1 : 0;

        Vec const to = from + Vec{any(-40, 40), any(-40, 40), any(-20, 20)};
        bool hides = false;
        for (auto const& t : world)
            if (auto const at = t.wall ? crossing(t, from, to - from) : std::nullopt)
                hides = hides || (*at >= 0 && *at <= 1);
        BOOST_TEST(scenery.hides(from, to) == hides);
        hidden += hides ? 1 : 0;
    }
    BOOST_TEST(floors > asked / 5);
    BOOST_TEST(hidden > asked / 5);
    BOOST_TEST(hidden < asked * 9 / 10);
}

// Any relief: against the ground looked at every tenth of a yard, where the difference is not a hair.
BOOST_AUTO_TEST_CASE(any_hills)
{
    std::mt19937 draw{12};
    auto tile = flat(0);
    auto const any = [&](double from, double to) { return std::uniform_real_distribution<double>{from, to}(draw); };
    for (auto& chunk : tile.heights)
        for (auto& height : chunk)
            height = static_cast<float>(any(0, 6));
    auto const terrain = terrain_of(tile, Village{{house()}});
    int hidden = 0;
    int looked = 0;
    for (int i = 0; i < 3000; ++i)
    {
        Vec const a{any(-500, -30), any(-500, -30), any(4, 9)};
        Vec const b = a + Vec{any(-30, 30), any(-30, 30), any(-2, 2)};
        double nearest = 1e9;
        double least = 1e9;
        double most = -1e9;
        for (int step = 0; step <= 1000; ++step)
        {
            auto const at = a + (b - a) * (step / 1000.0);
            auto const over = at.z - static_cast<double>(terrain.at(static_cast<float>(at.x), static_cast<float>(at.y), 1000).height);
            nearest = std::min(nearest, std::abs(over));
            least = std::min(least, over);
            most = std::max(most, over);
        }
        bool const crosses = least < -0.1 && most > 0.1;
        bool const clear = least > 0.1 || most < -0.1;
        if (!crosses && !clear)
            continue;
        ++looked;
        BOOST_TEST(terrain.sees(a, b) == clear);
        hidden += crosses ? 1 : 0;
    }
    BOOST_TEST(looked > 2000);
    BOOST_TEST(hidden > 300);
    BOOST_TEST(hidden < looked - 300);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(scenery_files)

BOOST_AUTO_TEST_CASE(a_tree)
{
    // All in one place, all alike: it still goes down.
    std::vector<Box> const same(5000, Box{{1, 1, 1}, {2, 2, 2}});
    auto const tree = make_tree(same, 4);
    BOOST_TEST(good_tree(tree.nodes, tree.frame, same.size()));
    BOOST_TEST(!good_tree(tree.nodes, tree.frame, same.size() - 1));
    BOOST_TEST(!good_tree(tree.nodes, {tree.frame.least, {1, 0, 1}}, same.size()));
    std::size_t seen = 0;
    walk(tree.nodes.data(), tree.frame, {0, 1.5, 1.5}, {3, 0, 0}, 1.0, [&](std::uint32_t, std::uint32_t count) {
        seen += count;
        return false;
    });
    BOOST_TEST(seen == same.size());
    BOOST_TEST(make_tree({}, 4).nodes.empty());
    // Those that nothing tells apart stay in their order: no library's own way to part them is seen in the file.
    BOOST_TEST(std::ranges::is_sorted(tree.order));
    // A node that would send a walk back, or out.
    for (std::uint32_t const link : {0U, 1U, 1'000'000U, leaf_bit | 15U << 27 | 4999U})
    {
        auto nodes = tree.nodes;
        for (std::size_t b = 0; b < 4; ++b)
            nodes[12 + b] = static_cast<std::uint8_t>(link >> (8 * b));
        BOOST_TEST(!good_tree(nodes, tree.frame, same.size()), link);
    }
}

BOOST_AUTO_TEST_CASE(refused)
{
    Village village{{house(), crate()}};
    village.models[0].groups[0].water = ModelSource::Water{.type = 1, .columns = 1, .rows = 1, .levels = {1, 1, 1, 1}, .squares = {true}};
    village.stand(0, {0, 0, 0}).areas = 0;
    village.areas = {{1, 1}, {2, 2}};
    village.stand(1, {5, 5, 5});
    auto const models = village.models_file();
    auto const map = scenery_bytes(tbc, 0, print_of(models), village.placements, village.areas);
    auto const models_error = [](Bytes bytes, Expansion e = tbc) {
        auto const read = Models::parse(std::move(bytes), e);
        return read ? std::string{} : read.error();
    };
    auto const good = std::make_shared<Models const>(Models::parse(models, tbc).value());
    auto const map_error = [&](Bytes bytes, Expansion e = tbc, std::uint32_t id = 0) {
        auto const read = Scenery::parse(std::move(bytes), e, id, good);
        return read ? std::string{} : read.error();
    };
    BOOST_TEST(models_error(models) == "");
    BOOST_TEST(map_error(map) == "");
    BOOST_TEST(models_error(models, Expansion::wotlk).contains("another version"));
    BOOST_TEST(map_error(map, Expansion::wotlk).contains("another version"));
    BOOST_TEST(map_error(map, tbc, 1).contains("of the map 0, not 1"));
    BOOST_TEST(map_error(scenery_bytes(tbc, 0, 77, village.placements, village.areas)).contains("other models"));
    for (std::size_t size = 0; size < models.size(); size += 13)
        BOOST_TEST(!models_error({models.begin(), models.begin() + static_cast<std::ptrdiff_t>(size)}).empty());
    for (std::size_t size = 0; size < map.size(); size += 13)
        BOOST_TEST(!map_error({map.begin(), map.begin() + static_cast<std::ptrdiff_t>(size)}).empty());
    for (auto const* const file : {&models, &map})
    {
        auto const error = [&](Bytes const& bytes) { return file == &models ? models_error(bytes) : map_error(bytes); };
        auto other = *file;
        other[4] = 9;
        BOOST_TEST(error(other).contains("cm_extract --only terrain"));
        other = *file;
        other.back() ^= 1;
        BOOST_TEST(error(other).contains("checksum"));
        other = *file;
        other[0] ^= 1;
        BOOST_TEST(error(other).contains("not a file of"));
        other = *file;
        other.push_back(0);
        BOOST_TEST(error(other).contains("its header says"));
    }
    // What a placement says that cannot be.
    auto const wrong = [&](auto&& change) {
        auto placements = village.placements;
        change(placements[0]);
        return map_error(scenery_bytes(tbc, 0, print_of(models), placements, village.areas));
    };
    BOOST_TEST(wrong([](Placement&) {}) == "");
    BOOST_TEST(wrong([](Placement& one) { one.model = 2; }).contains("its placement"));
    BOOST_TEST(wrong([](Placement& one) { one.areas = 1; }).contains("its placement"));
    BOOST_TEST(wrong([](Placement& one) { one.scale = 0; }).contains("its placement"));
    BOOST_TEST(wrong([](Placement& one) { one.turned = {1, 1, 1, 1}; }).contains("its placement"));
    BOOST_TEST(wrong([](Placement& one) { one.where[1] = std::numeric_limits<float>::quiet_NaN(); }).contains("its placement"));
}

// Signed, but wrong inside, any byte: refused, or walked within its bounds.
BOOST_AUTO_TEST_CASE(any_byte)
{
    Village village{{house(), crate()}};
    village.models[0].groups[0].water = ModelSource::Water{.type = 1, .columns = 2, .rows = 2, .x = -4, .y = -4, .levels = std::vector<float>(9, 1.0F), .squares = {true, true, false, true}};
    village.stand(0, {0, 0, 0}).areas = 0;
    village.areas = {{1, 1}, {2, 2}};
    for (int i = 0; i < 9; ++i)
        village.stand(1, {static_cast<float>(i), 5, 5});
    auto const models = village.models_file();
    auto const map = scenery_bytes(tbc, 0, print_of(models), village.placements, village.areas);
    std::mt19937 draw{4};
    int read_all = 0;
    constexpr int tries = 4000;
    for (int i = 0; i < tries; ++i)
    {
        auto broken = models;
        auto on_it = map;
        auto& bytes = i % 2 == 0 ? broken : on_it;
        std::size_t const head = i % 2 == 0 ? models_header : scenery_header;
        std::size_t const mark = i % 2 == 0 ? 12 : 24;
        bytes[i % 8 < 2 ? 24 + draw() % (head - 24) : head + draw() % (bytes.size() - head)] = static_cast<std::uint8_t>(draw());
        auto const sign = [&](Bytes& to, std::size_t from, std::size_t at) {
            auto const crc = crc32_z(0, to.data() + from, to.size() - from);
            for (std::size_t b = 0; b < 4; ++b)
                to[at + b] = static_cast<std::uint8_t>(crc >> (8 * b));
        };
        sign(bytes, head, mark);
        for (std::size_t b = 0; b < 4 && i % 2 == 0; ++b)
            on_it[28 + b] = broken[12 + b]; // made with these models
        auto read = Models::parse(broken, tbc);
        if (!read)
            continue;
        auto const scenery = Scenery::parse(on_it, tbc, 0, std::make_shared<Models const>(std::move(*read)));
        if (!scenery)
            continue;
        ++read_all;
        for (int c = 0; c < 60; ++c)
        {
            Vec const at{c % 8 * 2.4 - 9, c / 8 * 2.4 - 9, 7.5 - c % 5};
            static_cast<void>(scenery->below(at));
            static_cast<void>(scenery->hides(at, {at.y, at.x, -at.z}));
            static_cast<void>(scenery->pool(at));
        }
    }
    BOOST_TEST(read_all > tries / 10);
    BOOST_TEST(read_all < tries * 9 / 10);
}

BOOST_AUTO_TEST_SUITE_END()
