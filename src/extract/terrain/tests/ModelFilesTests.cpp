// SPDX-License-Identifier: MIT
#include "extract/terrain/ModelFiles.h"
#include "extract/terrain/tests/ModelFixture.h"

#include <boost/test/unit_test.hpp>

#include <bit>
#include <cmath>
#include <limits>
#include <numbers>
#include <utility>

using namespace cm;
using namespace cm::extract;
using namespace cm::extract::test;
using link::Expansion;
using terrain::Liquid;

namespace
{

LiquidKinds const kinds{{13, Liquid::water}, {14, Liquid::ocean}, {19, Liquid::magma}, {20, Liquid::slime}, {41, Liquid::water}};

BuildingGroup good(GroupSource const& source, Expansion e = Expansion::tbc, bool types = false)
{
    auto read = read_building_group(make_group(source), e, types, kinds);
    BOOST_TEST_REQUIRE(read.has_value(), (read ? "" : read.error()));
    return std::move(*read);
}
std::string bad(GroupSource const& source)
{
    auto const read = read_building_group(make_group(source), Expansion::tbc, false, kinds);
    return read ? std::string{} : read.error();
}

GroupSource triangle(std::uint8_t flags)
{
    return {.vertices = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}}, .triangles = {{{0, 1, 2}, flags}}};
}
GroupSource pool(std::uint32_t liquid, std::vector<std::uint8_t> squares, std::uint32_t flags = 0)
{
    return {.flags = flags, .liquid = liquid, .pool = GroupSource::Pool{.columns = 2, .corner = {1, 2, 99}, .levels = {1, 2, 3, 4, 5, 6}, .squares = std::move(squares)}};
}

} // namespace

BOOST_AUTO_TEST_SUITE(model_files)

BOOST_AUTO_TEST_CASE(a_building)
{
    auto const read = read_building(make_building({.groups = 3, .number = 77, .flags = 4,
        .sets = {{{.model = "World\\Lamp.mdx", .where = {1, 2, 3}, .turned = {0, 0, 2, 0}, .scale = 0.5F}}, {}, {{.model = "World\\Bed.mdx"}, {.model = "World\\Nothing.mdx", .scale = 0}}}}));
    BOOST_TEST_REQUIRE(read.has_value(), (read ? "" : read.error()));
    BOOST_TEST(read->groups == 3U);
    BOOST_TEST(read->number == 77U);
    BOOST_TEST(read->liquid_types);
    BOOST_TEST_REQUIRE(read->objects.size() == 3U);
    BOOST_TEST(read->objects[0].model == "World\\Lamp.mdx");
    BOOST_TEST((read->objects[0].where == std::array{1.0F, 2.0F, 3.0F}));
    BOOST_TEST((read->objects[0].turned == std::array{0.0F, 0.0F, 1.0F, 0.0F}));
    BOOST_TEST(read->objects[0].scale == 0.5F);
    BOOST_TEST(read->objects[0].set == 0U);
    BOOST_TEST(read->objects[1].model == "World\\Bed.mdx");
    BOOST_TEST(read->objects[1].set == 2U);
    BOOST_TEST(read->objects[2].model == ""); // of no size: not there, but it keeps its number
    BOOST_TEST(!read_building(make_building({.flags = 1}))->liquid_types);
    BOOST_TEST(!read_building({}).has_value());
    BOOST_TEST(read_building(make_building({.groups = 100'000})).error().contains("its groups"));
}

BOOST_AUTO_TEST_CASE(what_stops_a_body_and_the_sight)
{
    struct Case
    {
        std::uint8_t flags;
        bool stops;
        bool hides;
    };
    for (auto const& [flags, stops, hides] : {Case{0x20, true, true}, {0x08, true, true}, {0x61, true, true}, {0x00, true, true}, {0x24, false, false}, {0x04, false, false},
             {0x2C, false, false}, {0x22, true, false}, {0x0A, true, false}})
    {
        auto const read = good(triangle(flags));
        BOOST_TEST_CONTEXT("the flags " << int{flags})
        {
            BOOST_TEST_REQUIRE(read.group.triangles.size() == (stops ? 1U : 0U));
            if (stops)
                BOOST_TEST(read.group.triangles[0].see_through == !hides);
        }
    }
    // The walls the client never draws are told from the floors it does not draw either.
    for (auto const& [flags, never] : {std::pair<std::uint8_t, bool>{0x48, true}, {0x40, true}, {0x4A, true}, {0x08, false}, {0x00, false}, {0x20, false}, {0x60, false}, {0x68, false}})
    {
        auto const read = good(triangle(flags));
        BOOST_TEST_REQUIRE(read.group.triangles.size() == 1U);
        BOOST_TEST(read.group.triangles[0].never_drawn == never, "the flags " << int{flags});
        BOOST_TEST(read.group.triangles[0].see_through == ((flags & 2) != 0), "the flags " << int{flags});
    }
    // Only those its tree has, when it has one.
    auto source = triangle(0x20);
    source.triangles.push_back({{2, 1, 0}, 0x20});
    source.triangles.push_back({{1, 2, 0}, 0x20});
    source.in_tree = {1, 1, 999};
    source.objects = {4, 2};
    source.number = 55;
    source.flags = 0x2009;
    auto const read = good(source);
    BOOST_TEST_REQUIRE(read.group.triangles.size() == 1U);
    BOOST_TEST((read.group.triangles[0].corners == std::array<std::uint16_t, 3>{2, 1, 0}));
    BOOST_TEST(read.group.vertices.size() == 3U);
    BOOST_TEST(read.objects == (std::vector<std::uint16_t>{4, 2}), boost::test_tools::per_element());
    BOOST_TEST(read.number == 55U);
    BOOST_TEST(read.group.flags == 0x2009U);
    BOOST_TEST(read.group.box.max[2] == 10.0F);
    source.triangles[2].corners[1] = 3;
    BOOST_TEST(bad(source).contains("the triangles of a group"));
    source = triangle(0x20);
    source.vertices[1][0] = std::numeric_limits<float>::quiet_NaN();
    BOOST_TEST(bad(source).contains("the vertices of a group"));
}

BOOST_AUTO_TEST_CASE(the_water_of_a_building)
{
    struct Case
    {
        Expansion version;
        bool types; // the building says them by LiquidType's numbers
        std::uint32_t liquid;
        std::uint8_t square;
        std::uint32_t flags;
        std::uint16_t type; // 0: none
        Liquid kind;
    };
    using enum Expansion;
    for (auto const& c : {Case{classic, false, 15, 4, 0, 1, Liquid::water}, {tbc, false, 15, 0, 0, 1, Liquid::water}, {tbc, false, 15, 6, 0, 3, Liquid::magma},
             {tbc, false, 15, 0x43, 0, 4, Liquid::slime}, {wotlk, false, 15, 4, 0, 13, Liquid::water}, {wotlk, false, 15, 4, 0x80000, 14, Liquid::ocean},
             {wotlk, false, 15, 2, 0, 19, Liquid::magma}, {wotlk, true, 5, 4, 0, 13, Liquid::water}, {wotlk, true, 41, 4, 0, 41, Liquid::water},
             {wotlk, true, 3, 4, 0, 19, Liquid::magma}, {wotlk, true, 0, 7, 0, 20, Liquid::slime}, {wotlk, true, 99, 4, 0, 0, {}}})
    {
        BOOST_TEST_CONTEXT(link::to_string(c.version) << ", liquid " << c.liquid << ", square " << int{c.square})
        {
            auto const& water = good(pool(c.liquid, {0x0F, c.square}, c.flags), c.version, c.types).group.water;
            BOOST_TEST_REQUIRE(water.has_value() == (c.type != 0));
            if (!water)
                continue;
            BOOST_TEST(water->type == c.type);
            BOOST_TEST((water->kind == c.kind));
            BOOST_TEST(!water->everywhere);
            BOOST_TEST(water->columns == 2U);
            BOOST_TEST(water->rows == 1U);
            BOOST_TEST(water->x == 1.0F);
            BOOST_TEST(water->y == 2.0F);
            BOOST_TEST(water->levels == (std::vector<float>{1, 2, 3, 4, 5, 6}), boost::test_tools::per_element());
            BOOST_TEST((water->squares == std::vector<bool>{false, true}));
        }
    }
    BOOST_TEST(!good(pool(15, {0x0F, 0xFF})).group.water.has_value()); // on no square
    // Without squares: a cave that is all under water, before 3.3.5a and in its old buildings.
    GroupSource cave{.liquid = 0};
    BOOST_TEST_REQUIRE(good(cave).group.water.has_value());
    BOOST_TEST(good(cave).group.water->everywhere);
    BOOST_TEST(good(cave).group.water->level == 10.0F);
    BOOST_TEST(!good(cave, wotlk, true).group.water.has_value());
    BOOST_TEST(!good({.liquid = 15}).group.water.has_value());
    auto wrong = pool(15, {4});
    BOOST_TEST(bad(wrong).contains("the water of a group"));
}

BOOST_AUTO_TEST_CASE(an_object)
{
    for (auto const e : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
    {
        auto const read = read_object(make_object(e, {{0, 0, 0}, {1, 0, 0}, {0, 1, 5}}, {0, 1, 2, 2, 1, 0}));
        BOOST_TEST_REQUIRE(read.has_value(), (read ? "" : read.error()));
        BOOST_TEST(!read->building);
        BOOST_TEST_REQUIRE(read->groups.size() == 1U);
        BOOST_TEST_REQUIRE(read->groups[0].triangles.size() == 2U);
        BOOST_TEST((read->groups[0].triangles[1].corners == std::array<std::uint16_t, 3>{2, 1, 0}));
        BOOST_TEST(read->box()->max[2] == 5.0F);
        BOOST_TEST(!read_object(make_object(e, {}, {}))->box().has_value());
        BOOST_TEST(!read_object(make_object(e, {{0, 0, 0}}, {0, 0, 1})).has_value());
        BOOST_TEST(!read_object(make_object(e, {{0, 0, 0}}, {0, 0})).has_value());
    }
}

// Against the angles worked out by hand: around y first of their axes, that is up; and half a turn more.
BOOST_AUTO_TEST_CASE(how_things_are_turned)
{
    auto const turned = [](std::array<float, 3> const& degrees, terrain::Vec const& what) {
        auto const by = turned_by(degrees);
        auto const out = terrain::turn({by[0], by[1], by[2], by[3]}, what);
        return std::array{std::round(out.x * 1000) / 1000 + 0.0, std::round(out.y * 1000) / 1000 + 0.0, std::round(out.z * 1000) / 1000 + 0.0};
    };
    using Is = std::array<double, 3>;
    BOOST_TEST((turned({0, 0, 0}, {1, 2, 3}) == Is{-1, -2, 3}));
    BOOST_TEST((turned({0, 90, 0}, {1, 0, 0}) == Is{0, -1, 0}));
    BOOST_TEST((turned({90, 180, 0}, {1, 0, 0}) == Is{0, 0, -1}));  // it leans forward
    BOOST_TEST((turned({0, 180, 90}, {0, 1, 0}) == Is{0, 0, 1}));   // to its side
    BOOST_TEST((turned({90, 270, 0}, {0, 0, 1}) == Is{0, 1, 0}));
}

// Near what the system's own functions say, and to the last bit the same on every system: the number is that of all of them.
BOOST_AUTO_TEST_CASE(turned_the_same_on_every_system)
{
    auto const reference = [](double degrees) { return degrees * std::numbers::pi / 360; };
    std::uint32_t print = 2166136261U;
    for (int i = -7300; i <= 7300; ++i)
    {
        auto const by = static_cast<float>(i) * 0.0987F;
        auto const only = turned_by({0, by, 0});
        auto const half = reference(static_cast<double>(by) + 180);
        BOOST_TEST_REQUIRE(std::abs(static_cast<double>(only[2]) - std::sin(half)) < 1e-7, by);
        BOOST_TEST_REQUIRE(std::abs(static_cast<double>(only[3]) - std::cos(half)) < 1e-7, by);
        for (auto const part : turned_by({by, by * 0.7F, by * -1.3F}))
            print = (print ^ std::bit_cast<std::uint32_t>(part)) * 16777619U;
    }
    BOOST_TEST(print == 1088506902U);
}

BOOST_AUTO_TEST_CASE(cut_or_any_byte)
{
    auto const building = make_building({.groups = 1, .sets = {{{.model = "World\\Lamp.mdx"}}}});
    auto const group = make_group({.vertices = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}}, .triangles = {{{0, 1, 2}, 0x20}}, .in_tree = {0}, .objects = {0},
        .pool = GroupSource::Pool{.levels = {1, 2, 3, 4}, .squares = {4}}});
    auto const object = make_object(Expansion::wotlk, {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}}, {0, 1, 2});
    auto const read_group = [](std::span<const std::uint8_t> bytes) { return read_building_group(bytes, Expansion::wotlk, false, kinds); };
    BOOST_TEST_REQUIRE(read_group(group).has_value());
    // What follows the water is not read: a client's own file lacks its last byte.
    constexpr std::size_t colours = 16;
    BOOST_TEST(read_group(std::span{group}.first(group.size() - 1)).has_value());
    for (std::size_t size = 0; size < group.size() - colours; ++size)
        if (auto const read = read_group(std::span{group}.first(size)))
            BOOST_TEST(read->group.triangles.size() == 1U, size); // cut between two parts that a group may lack
    for (std::size_t size = 0; size < building.size() - 1; ++size)
        if (auto const read = read_building(std::span{building}.first(size)))
            BOOST_TEST(read->groups == 1U, size);
    for (std::size_t size = 0; size < object.size(); ++size)
        BOOST_TEST(!read_object(std::span{object}.first(size)).has_value(), size);
    std::uint32_t seed = 5;
    for (int i = 0; i < 6000; ++i)
        for (auto const* const file : {&building, &group, &object})
        {
            auto broken = *file;
            for (int k = 0; k < 3; ++k)
            {
                seed = seed * 1664525 + 1013904223;
                broken[(seed >> 8) % broken.size()] = static_cast<std::uint8_t>(seed >> 3);
            }
            static_cast<void>(read_building(broken));
            static_cast<void>(read_object(broken));
            if (auto const read = read_group(broken))
                static_cast<void>(encode(terrain::ModelSource{.building = true, .groups = {read->group}}));
        }
}

BOOST_AUTO_TEST_SUITE_END()
