// SPDX-License-Identifier: MIT
// Where a unit is on its path: against numbers counted apart. How long the official servers gave to a flight: tests/PathsTests.cpp of game/client.
#include "game/movement/Curve.h"

#include <boost/test/unit_test.hpp>

#include <array>
#include <cstdint>
#include <limits>
#include <numbers>
#include <vector>

using namespace cm::movement;

namespace
{

constexpr Point from{10, 20, 30};
constexpr std::array points{Point{40, 60, 50}, Point{140, 80, 90}, Point{200, 300, 90}, Point{150, 420, 40}};

} // namespace

BOOST_AUTO_TEST_SUITE(curve)

BOOST_AUTO_TEST_CASE(a_flight)
{
    auto const times = passing_times(from, points, 30);
    BOOST_TEST(times == (std::vector<std::uint32_t>{1796, 5448, 13050, 17693}), boost::test_tools::per_element());
    auto const flight = Curve::flown(from, 1, points);
    BOOST_TEST(flight.length() == 542.2776F, boost::test_tools::tolerance(0.00001F));
    struct Seen
    {
        std::uint32_t passed;
        Point at;
        float facing;
    };
    for (auto const& one : {Seen{0, from, 0.9287F}, Seen{500, {14.2534F, 28.8431F, 33.5538F}, 1.1791F}, Seen{1500, {30.6490F, 54.0719F, 45.3003F}, 0.6996F},
             Seen{3000, {68.1727F, 60.9215F, 62.6950F}, -0.1224F}, Seen{5448, {137.5871F, 76.6540F, 89.3702F}, 0.9080F}, Seen{7000, {155.6707F, 111.2076F, 93.2526F}, 1.1812F},
             Seen{9999, {185.3333F, 207.4415F, 95.5468F}, 1.3389F}, Seen{17692, {150.0054F, 419.9870F, 40.0054F}, 1.9661F}, Seen{17693, points.back(), 1.9656F}, Seen{99999, points.back(), 1.9656F}})
    {
        auto const place = flight.at(one.passed, times.back());
        BOOST_TEST(distance(place.at, one.at) < 0.001, one.passed);
        BOOST_TEST(place.facing == one.facing, boost::test_tools::tolerance(0.001F));
    }
    // By every point it is given.
    for (std::size_t i = 0; i < points.size(); ++i)
        BOOST_TEST(distance(flight.at_distance(flight.length_before(i + 2)).at, points.at(i)) < 0.001);
    // One where it is already: as its clients, passed over.
    std::vector<Point> again{{10.01F, 20, 30}};
    again.insert(again.end(), points.begin(), points.end());
    BOOST_TEST(Curve::flown(from, 1, again).length() == flight.length());
}

BOOST_AUTO_TEST_CASE(on_foot)
{
    std::array const way{Point{40, 60, 30}, Point{40, 160, 30}, Point{40, 160, 35}};
    auto const walk = Curve::straight(from, way);
    BOOST_TEST(walk.length() == 155.0F);
    auto const half = walk.at(1000, 2000);
    BOOST_TEST(distance(half.at, {40, 87.5F, 30}) < 0.001);
    BOOST_TEST(half.facing == std::numbers::pi_v<float> / 2, boost::test_tools::tolerance(0.0001F));
    BOOST_TEST(distance(walk.at_distance(152).at, {40, 160, 32}) < 0.001);
    BOOST_TEST(walk.at_distance(152).facing == 0.0F);
    BOOST_TEST(distance(walk.at_distance(-5).at, from) == 0);
    BOOST_TEST(distance(walk.at_distance(1000).at, way.back()) == 0);
}

BOOST_AUTO_TEST_CASE(the_same_point_twice)
{
    std::array const way{Point{40, 60, 30}, Point{40, 60, 30}, Point{70, 100, 30}};
    for (auto const& path : {Curve::straight(from, way), Curve::flown(from, 0, way)})
        for (std::uint32_t passed = 0; passed <= 100; ++passed)
        {
            auto const at = path.at(passed, 100).at;
            BOOST_TEST_REQUIRE((at.x >= 0 && at.x <= 71 && at.y >= 15 && at.y <= 101), passed);
        }
}

BOOST_AUTO_TEST_CASE(without_a_way)
{
    BOOST_TEST((Curve{}.at(5, 10).at == Point{}));
    BOOST_TEST((Curve::straight(from, {}).at(5, 10).at == from));
    BOOST_TEST((Curve::flown(from, 1, {}).at(5, 0).at == from));
    BOOST_TEST((Curve::through({from}).at(5, 10).at == from));
    BOOST_TEST(passing_times(from, {}, 30).empty());
    BOOST_TEST((passing_times(from, points, 0) == std::vector<std::uint32_t>(4, 0U)));
    BOOST_TEST(passing_times(from, points, 1e-9).back() == std::numeric_limits<std::uint32_t>::max());
}

BOOST_AUTO_TEST_SUITE_END()
