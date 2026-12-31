// SPDX-License-Identifier: MIT
// What a server makes a unit do: official packets read, and written again byte for byte.
#include "Bytes.h"

#include "game/client/packets/Paths.h"
#include "game/client/testing/ScopedVersion.h"

#include <boost/test/unit_test.hpp>

using namespace cm::client;
using cm::client::testing::all_versions;
using cm::client::testing::from_hex;
using cm::client::testing::ScopedVersion;

namespace
{

UnitMove official(char const* hex)
{
    auto const body = from_hex(hex);
    auto const read = read_unit_move(body);
    BOOST_TEST_REQUIRE(read.has_value(), read.error());
    BOOST_TEST(write_unit_move(*read) == body, boost::test_tools::per_element());
    for (std::size_t i = 0; i < body.size(); ++i)
        BOOST_TEST(!read_unit_move(std::span{body}.first(i)).has_value());
    return *read;
}

} // namespace

BOOST_AUTO_TEST_SUITE(client_paths)

BOOST_AUTO_TEST_CASE(in_1_12_1)
{
    ScopedVersion const version{Expansion::classic};
    auto const three = official("a7e0870140f02e28cf4410f8d544aee41343c77056000000010000b705000003000000588bce442115d544ae641543f487bf00feefbfff");
    BOOST_TEST(three.points.size() == 3U);
    BOOST_TEST(three.ms == 1463U);
    BOOST_TEST(std::abs(three.points.at(0).x - 1655.354F) < 0.01F);
    BOOST_TEST(std::abs(three.points.at(1).y - 1705.410F) < 0.01F);
    BOOST_TEST(std::abs(three.points.at(2).z - 149.393F) < 0.01F);
    auto const turns = official("a3d32810f0e589c2c5a02fa04357a2bf43096804010495c3cf3f000100000000000001000000e589c2c5a02fa04357a2bf43");
    BOOST_TEST(turns.turned.has_value());
    BOOST_TEST((turns.points == std::vector<PathPoint>{turns.from}));
}

BOOST_AUTO_TEST_CASE(in_3_3_5a)
{
    ScopedVersion const version{Expansion::wotlk};
    auto const four = official("fb77f99f8f6f40f10005010bc6b0821e449b0bc742e1a2660b00001000005707000004000000dbb30ac60bf52044ac74c0420f3800fe092000fef9e73ffe");
    BOOST_TEST(four.points.size() == 4U);
    BOOST_TEST(std::abs(four.points.at(0).x + 8890.359F) < 0.01F);
    BOOST_TEST(std::abs(four.points.at(2).y - 639.935F) < 0.01F);
    BOOST_TEST(std::abs(four.points.at(1).z - 99.875F) < 0.01F);
    BOOST_TEST(official("dbdd5fe00c30f1002fe202458a9f92c5717a24420dd7550901").points.empty()); // it stops
    BOOST_TEST(official("db145c5e7a30f1004712cd45be97e14494681d44f6b2f90404ff99cebf0010000000000000010000004712cd45be97e14494681d44").turned.has_value());
}

BOOST_AUTO_TEST_CASE(in_each_version)
{
    UnitMove const move{.guid = 7, .from = {.x = 100, .y = -50, .z = 10}, .id = 9, .points = {{.x = 95.25F, .y = -60, .z = 12.5F}, {.x = 80, .y = -70, .z = 8}}, .ms = 4000, .turned = {}};
    for (auto const expansion : all_versions)
    {
        ScopedVersion const version{expansion};
        auto const body = write_unit_move(move);
        BOOST_TEST((read_unit_move(body).value() == move));
        BOOST_TEST(body.size() == (expansion == Expansion::wotlk ? 48U : 47U));
        BOOST_TEST((write_client_control(7, false) == std::vector<std::uint8_t>{1, 7, 0}));
        BOOST_TEST((write_client_control(7, true) == std::vector<std::uint8_t>{1, 7, 1}));
    }
}

BOOST_AUTO_TEST_SUITE_END()
