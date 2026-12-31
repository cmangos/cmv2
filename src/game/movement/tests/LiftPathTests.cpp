// SPDX-License-Identifier: MIT
#include "game/movement/LiftPath.h"

#include <boost/test/unit_test.hpp>

#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <vector>

using namespace cm::movement;

BOOST_AUTO_TEST_SUITE(lift_path)

BOOST_AUTO_TEST_CASE(from_step_to_step_and_again)
{
    // Waits a second, goes up in two, waits, comes back; given in another order.
    LiftPath const path{{{7000, {}}, {0, {}}, {1000, {}}, {3000, {0, 4, 40}}, {5000, {0, 4, 40}}}};
    BOOST_TEST(path.period_ms() == 7000U);
    for (auto const& [clock, offset] : {std::pair{0U, Point{}}, std::pair{999U, Point{}}, std::pair{2000U, Point{0, 2, 20}}, std::pair{3000U, Point{0, 4, 40}}, std::pair{4500U, Point{0, 4, 40}},
             std::pair{5500U, Point{0, 3, 30}}, std::pair{7000U, Point{}}, std::pair{9000U, Point{0, 2, 20}}})
        BOOST_TEST(distance(path.offset_at(clock), offset) < 0.001, clock);
    // The clock goes past its end after 49 days: from there it begins again, as at the clients.
    constexpr std::uint32_t last = 0xFFFF'FFFF;
    BOOST_TEST(distance(path.offset_at(last), path.offset_at(last % 7000)) == 0);
}

BOOST_AUTO_TEST_CASE(what_does_not_move)
{
    BOOST_TEST(LiftPath{}.period_ms() == 0U);
    BOOST_TEST((LiftPath{}.offset_at(5) == Point{}));
    LiftPath const one{{{0, {1, 2, 3}}}};
    BOOST_TEST(one.period_ms() == 0U);
    BOOST_TEST((one.offset_at(77) == Point{1, 2, 3}));
    LiftPath const late{{{500, {1, 2, 3}}, {1000, {1, 2, 5}}}}; // nothing says where it is before
    BOOST_TEST((late.offset_at(100) == Point{1, 2, 3}));
}

// Turned to the left by the angle of the elevator: a way that goes ahead (x) goes where it faces; one that goes to its left (y), to its left.
BOOST_AUTO_TEST_CASE(turned_as_the_elevator_is)
{
    for (float const angle : {0.0F, 0.7F, 2.0F, -1.2F})
    {
        std::array const rotation{0.0F, 0.0F, std::sin(angle / 2), std::cos(angle / 2)};
        Point const expected{3 * std::cos(angle) - 2 * std::sin(angle), 3 * std::sin(angle) + 2 * std::cos(angle), 5};
        BOOST_TEST(distance(turned(rotation, {3, 2, 5}), expected) < 0.0001);
    }
    // Lying on its side: a quarter of a turn about x takes y up.
    float const half = std::numbers::sqrt2_v<float> / 2;
    BOOST_TEST(distance(turned({half, 0, 0, half}, {1, 2, 0}), {1, 0, 2}) < 0.0001);
}

BOOST_AUTO_TEST_SUITE_END()
