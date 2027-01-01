// SPDX-License-Identifier: MIT
// The file of the game's objects: what is written is read, and nothing of a damaged one is believed.
#include "terrain/Objects.h"
#include "terrain/ObjectsFile.h"

#include <boost/test/unit_test.hpp>
#include <zlib.h>

#include <cmath>
#include <numbers>

using namespace cm;
using link::Expansion;
using namespace cm::terrain;

namespace
{

using Bytes = std::vector<std::uint8_t>;

ModelSource plate()
{
    ModelSource out;
    out.groups.push_back({.flags = 0, .box = {}, .vertices = {{0, -1, 0}, {0, 1, 0}, {0, 1, 2}}, .triangles = {{{0, 1, 2}, true}}});
    return out;
}

Bytes file()
{
    std::vector<Display> const displays{{.number = 3, .solid = Solid::passes, .model = unknown, .box = {}},
        {.number = 7, .solid = Solid::stops, .model = 1, .box = {{0, -1, 0}, {0, 1, 2}}}, {.number = 9, .solid = Solid::stops, .model = 0, .box = {{-1, -1, 0}, {1, 1, 2}}},
        {.number = 4000000000U, .solid = Solid::lacks, .model = unknown, .box = {}}};
    auto two = plate();
    two.building = true;
    return objects_bytes(Expansion::tbc, {encode(two), encode(plate())}, displays);
}

void set(Bytes& to, std::size_t at, std::uint32_t value)
{
    for (std::size_t b = 0; b < 4; ++b)
        to[at + b] = static_cast<std::uint8_t>(value >> (8 * b));
}
void seal(Bytes& bytes)
{
    set(bytes, 12, static_cast<std::uint32_t>(crc32_z(0, bytes.data() + models_header, bytes.size() - models_header)));
}

} // namespace

BOOST_AUTO_TEST_SUITE(objects)

BOOST_AUTO_TEST_CASE(what_is_written_is_read)
{
    auto const all = Objects::parse(file(), Expansion::tbc);
    BOOST_TEST_REQUIRE(all.has_value(), (all ? "" : all.error()));
    BOOST_TEST((all->display(3)->solid == Solid::passes));
    BOOST_TEST((all->display(4000000000U)->solid == Solid::lacks));
    for (auto const number : {0U, 4U, 8U, 10U, 4000000001U})
        BOOST_TEST(!all->display(number).has_value(), number);
    BOOST_TEST(all->display(7)->box.max[2] == 2.0F);
    BOOST_TEST(!all->model_of(7)->building());
    BOOST_TEST(all->model_of(9)->building());
    BOOST_TEST(all->model_of(7)->triangles() == 1U);
}

// Flat as it stands there, not as its file has it: a plate that faces between two axes of the world stops a body.
BOOST_AUTO_TEST_CASE(flat_where_it_stands)
{
    auto const turned = [](double degrees) {
        auto const half = degrees * std::numbers::pi / 360;
        return Placement{.where = {3732.66F, -5026.17F, 152.72F}, .turned = {0, 0, static_cast<float>(std::sin(half)), static_cast<float>(std::cos(half))}, .box = {}};
    };
    Display const wall{.number = 1, .solid = Solid::stops, .model = 0, .box = {{0, -16, 0}, {0, 16, 20}}};
    BOOST_TEST(wall.flat_at(turned(0)));
    BOOST_TEST(!wall.flat_at(turned(30)));
    Display const carpet{.number = 1, .solid = Solid::stops, .model = 0, .box = {{-2, -2, 1}, {2, 2, 1}}};
    BOOST_TEST(carpet.flat_at(turned(30)));
    Display const crate{.number = 1, .solid = Solid::stops, .model = 0, .box = {{-2, -2, 0}, {2, 2, 1}}};
    BOOST_TEST(!crate.flat_at(turned(0)));
}

BOOST_AUTO_TEST_CASE(nothing_of_a_damaged_one)
{
    auto const good = file();
    BOOST_TEST(!Objects::parse(good, Expansion::wotlk).has_value());
    for (std::size_t size = 0; size < good.size(); size += 7)
        BOOST_TEST(!Objects::parse(Bytes{good.begin(), good.begin() + static_cast<std::ptrdiff_t>(size)}, Expansion::tbc).has_value());
    constexpr std::size_t displays = models_header + 2 * 16;
    auto const refused = [&](std::size_t at, std::uint32_t value) {
        auto bytes = good;
        set(bytes, at, value);
        BOOST_TEST(!Objects::parse(bytes, Expansion::tbc).has_value()); // by its checksum
        seal(bytes);
        return !Objects::parse(bytes, Expansion::tbc).has_value();
    };
    BOOST_TEST(refused(24, 0xFFFFFFFF)); // more models than it has
    BOOST_TEST(refused(28, 0xFFFFFFFF)); // more displays
    BOOST_TEST(refused(models_header, models_header)); // a model in the index
    BOOST_TEST(refused(displays, 7)); // twice the same
    BOOST_TEST(refused(displays + 4, 0));
    BOOST_TEST(refused(displays + 4, 6));
    BOOST_TEST(refused(displays + 8, 0)); // one passes through it, and it has a model
    BOOST_TEST(refused(displays + display_size + 8, 2)); // one that is not there
    BOOST_TEST(refused(displays + display_size + 8, unknown));
    BOOST_TEST(refused(displays + display_size + 12, 0x7FC00000)); // not a number
    BOOST_TEST(!refused(displays, 2));
}

// Data made before there were any: it is said, with what to type.
BOOST_AUTO_TEST_CASE(data_without_them)
{
    auto const none = Objects::of("no such folder", Expansion::tbc);
    BOOST_TEST_REQUIRE(!none.has_value());
    BOOST_TEST(none.error().contains("--only objects"), none.error());
}

BOOST_AUTO_TEST_SUITE_END()
