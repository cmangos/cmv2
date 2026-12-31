// SPDX-License-Identifier: MIT
// The way of a ship: against numbers counted apart, by another program that finds the periods and the places of the official servers from the clients'
// data. The way itself is invented.
#include "game/movement/ShipPath.h"

#include <boost/test/unit_test.hpp>

#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <span>
#include <vector>

using namespace cm::movement;

namespace
{

constexpr ShipNode node(std::uint32_t map, Point at) { return {.map = map, .at = at}; }
constexpr ShipNode stop(std::uint32_t map, Point at, std::uint32_t wait_ms) { return {.map = map, .at = at, .stops = true, .wait_ms = wait_ms}; }
constexpr ShipNode leap(std::uint32_t map, Point at) { return {.map = map, .at = at, .leaps = true}; }

// Three legs: two stops near each other, then a leap; no stop; another map, where the stops of the first point and of the last do not count.
constexpr std::array nodes{node(0, {0, 0, 0}), node(0, {100, 0, 0}), node(0, {300, 50, 10}), stop(0, {400, 200, 10}, 60000), stop(0, {420, 215, 12}, 5000), node(0, {600, 300, 30}),
    node(0, {900, 310, 50}), leap(0, {1000, 310, 50}), node(0, {-500, -500, 0}), node(0, {-500, -400, 0}), node(0, {-450, -100, 20}), node(0, {-300, 0, 20}),
    stop(1, {2000, 2000, 5}, 9000), node(1, {2000, 2100, 5}), node(1, {2050, 2300, 5}), stop(1, {2100, 2400, 5}, 30000), node(1, {2100, 2900, 5}), stop(1, {2100, 3000, 5}, 7000)};

struct Seen
{
    std::uint32_t clock_ms;
    std::uint32_t map;
    Point at;
    float facing;
    bool moored;
};
constexpr std::array fast{
    Seen{0, 0, {100.0000F, 0.0000F, 0.0000F}, -2.9766F, false},
    Seen{1000, 0, {122.1728F, 3.3560F, 0.8979F}, -2.9999F, false},
    Seen{16369, 0, {373.4705F, 150.6638F, 10.2787F}, -2.0375F, false},
    Seen{26422, 0, {399.6288F, 199.4842F, 9.9941F}, -2.1897F, false},
    Seen{27922, 0, {400.0000F, 200.0000F, 10.0000F}, -2.1993F, true},
    Seen{30400, 0, {400.0000F, 200.0000F, 10.0000F}, -2.1993F, true},
    Seen{30422, 0, {400.0000F, 200.0000F, 10.0000F}, -2.1993F, true},
    Seen{70155, 0, {400.0000F, 200.0000F, 10.0000F}, -2.1993F, true},
    Seen{98284, 0, {417.0047F, 213.5393F, 11.6955F}, -2.6989F, false},
    Seen{99784, 0, {420.0000F, 215.0000F, 12.0000F}, -2.6775F, true},
    Seen{102284, 0, {420.0000F, 215.0000F, 12.0000F}, -2.6775F, true},
    Seen{116926, 0, {469.1443F, 244.2236F, 17.3404F}, -2.5993F, false},
    Seen{144988, 0, {-464.9601F, -141.7052F, 17.5301F}, -1.8338F, false},
    Seen{163697, 1, {2088.4051F, 2343.2133F, 5.0000F}, -2.0432F, false},
    Seen{170683, 1, {2099.7556F, 2397.1633F, 5.0000F}, -1.6596F, false},
    Seen{172183, 1, {2100.0000F, 2400.0000F, 5.0000F}, -1.6536F, true},
    Seen{174683, 1, {2100.0000F, 2400.0000F, 5.0000F}, -1.6536F, true},
    Seen{180066, 1, {2100.0000F, 2400.0000F, 5.0000F}, -1.6536F, true},
    Seen{198775, 1, {2100.0000F, 2400.0000F, 5.0000F}, -1.6536F, true},
    Seen{222160, 1, {2103.6030F, 2589.8122F, 5.0000F}, -1.5658F, false},
    Seen{233852, 1, {2100.0000F, 2899.9815F, 5.0000F}, -1.5707F, false},
    Seen{234853, 0, {122.1728F, 3.3560F, 0.8979F}, -2.9999F, false},
};
constexpr std::array slow{
    Seen{0, 0, {100.0000F, 0.0000F, 0.0000F}, -2.9766F, false},
    Seen{1000, 0, {105.9904F, 0.9637F, 0.2141F}, -2.9870F, false},
    Seen{25211, 0, {295.4348F, 47.1073F, 9.8393F}, -2.5990F, false},
    Seen{46822, 0, {394.7589F, 191.8624F, 9.9618F}, -2.1021F, false},
    Seen{48560, 0, {398.8759F, 198.4056F, 9.9838F}, -2.1713F, false},
    Seen{50060, 0, {400.0000F, 200.0000F, 10.0000F}, -2.1993F, true},
    Seen{52560, 0, {400.0000F, 200.0000F, 10.0000F}, -2.1993F, true},
    Seen{108051, 0, {400.0000F, 200.0000F, 10.0000F}, -2.1993F, true},
    Seen{115624, 0, {412.1457F, 211.3800F, 11.1730F}, -2.7548F, false},
    Seen{117124, 0, {420.0000F, 215.0000F, 12.0000F}, -2.6775F, true},
    Seen{119624, 0, {420.0000F, 215.0000F, 12.0000F}, -2.6775F, true},
    Seen{180085, 0, {861.1212F, 309.7752F, 47.8559F}, 3.1365F, false},
    Seen{223306, 0, {-452.9870F, -106.3871F, 19.6669F}, -1.9840F, false},
    Seen{252119, 1, {2056.6538F, 2314.6481F, 5.0000F}, -2.1394F, false},
    Seen{264825, 1, {2099.2428F, 2391.7636F, 5.0000F}, -1.6716F, false},
    Seen{266325, 1, {2100.0000F, 2400.0000F, 5.0000F}, -1.6536F, true},
    Seen{268825, 1, {2100.0000F, 2400.0000F, 5.0000F}, -1.6536F, true},
    Seen{277331, 1, {2100.0000F, 2400.0000F, 5.0000F}, -1.6536F, true},
    Seen{306145, 1, {2102.5350F, 2450.7853F, 5.0000F}, -1.5998F, false},
    Seen{342162, 1, {2101.4771F, 2773.3424F, 5.0000F}, -1.5558F, false},
    Seen{360170, 1, {2100.0000F, 2899.9955F, 5.0000F}, -1.5707F, false},
    Seen{361171, 0, {105.9904F, 0.9637F, 0.2141F}, -2.9870F, false},
};

void check(ShipPath const& path, std::span<Seen const> all)
{
    for (auto const& one : all)
        BOOST_TEST_CONTEXT(one.clock_ms)
        {
            auto const ship = path.at(one.clock_ms);
            BOOST_TEST(ship.map == one.map);
            BOOST_TEST(distance(ship.at, one.at) < 0.005);
            BOOST_TEST(std::fabs(std::remainder(ship.facing - one.facing, 2 * std::numbers::pi_v<float>)) < 0.002F);
            BOOST_TEST(ship.moored == one.moored);
        }
}

} // namespace

BOOST_AUTO_TEST_SUITE(ship_path)

BOOST_AUTO_TEST_CASE(its_period_and_its_legs_to_the_millisecond)
{
    ShipPath const path{nodes, 30, 1};
    BOOST_TEST(path.period_ms() == 233853U);
    BOOST_TEST_REQUIRE(path.legs() == 3U);
    BOOST_TEST((path.leg(0).start_ms == 0U && path.leg(0).end_ms == 136524U && path.leg(0).map == 0U));
    BOOST_TEST((path.leg(1).start_ms == 136524U && path.leg(1).end_ms == 146722U && path.leg(1).map == 0U));
    BOOST_TEST((path.leg(2).start_ms == 146722U && path.leg(2).end_ms == 233853U && path.leg(2).map == 1U));
    BOOST_TEST(ShipPath(nodes, 8, 3).period_ms() == 360171U);
}

BOOST_AUTO_TEST_CASE(its_legs_and_its_stops_by_the_clock)
{
    ShipPath const path{nodes, 30, 1};
    for (std::uint32_t const clock : {0U, 136523U, 136524U, 146722U, 233852U, 233853U, 4'000'000'000U})
        BOOST_TEST(path.leg_at(clock) == path.at(clock).leg);
    BOOST_TEST((path.leg_at(136523) == 0U && path.leg_at(136524) == 1U && path.leg_at(233853) == 0U));
    auto const stops = path.stops();
    BOOST_TEST(!stops.empty());
    for (auto const& stop : stops)
        BOOST_TEST((path.at(stop.arrives_ms).moored && path.at(stop.leaves_ms - 1).moored && !path.at(stop.arrives_ms - 1).moored && !path.at(stop.leaves_ms).moored));
    BOOST_TEST((ShipPath{}.stops().empty() && ShipPath{}.leg_at(5) == 0U));
}

BOOST_AUTO_TEST_CASE(where_it_is)
{
    check(ShipPath{nodes, 30, 1}, fast);
    check(ShipPath{nodes, 8, 3}, slow);
}

// From each moment to the next, no farther than its speed; at once only at the end of a leg.
BOOST_AUTO_TEST_CASE(it_never_jumps_but_from_leg_to_leg)
{
    for (auto const [speed, acceleration] : {std::array{30.0F, 1.0F}, std::array{8.0F, 3.0F}, std::array{1.0F, 1.0F}})
    {
        ShipPath const path{nodes, speed, acceleration};
        auto last = path.at(0);
        for (std::uint32_t clock = 50; clock < path.period_ms(); clock += 50)
        {
            auto const now = path.at(clock);
            if (now.leg == last.leg)
                BOOST_TEST_REQUIRE(distance(now.at, last.at) <= 0.05 * speed * 3 + 0.01, clock); // faster where a short piece of the curve meets a long one, for the clients too
            else
                BOOST_TEST(now.leg == last.leg + 1);
            last = now;
        }
    }
}

BOOST_AUTO_TEST_CASE(what_goes_nowhere)
{
    for (auto const& path : {ShipPath{}, ShipPath{{}, 30, 1}, ShipPath{nodes, 0, 1}, ShipPath{nodes, 30, 0}, ShipPath{nodes, -1, 1}, ShipPath{nodes, std::numeric_limits<float>::quiet_NaN(), 1},
             ShipPath{nodes, std::numeric_limits<float>::infinity(), 1}, ShipPath{std::span{nodes}.first(3), 30, 1}})
    {
        BOOST_TEST(path.period_ms() == 0U);
        BOOST_TEST(!path.at(12345).moored);
    }
    // Too few points on a map to move there: it only waits.
    ShipPath const short_one{std::array{node(0, {1, 0, 0}), stop(0, {2, 0, 0}, 4000), node(0, {3, 0, 0})}, 30, 1};
    BOOST_TEST(short_one.period_ms() == 4000U);
    BOOST_TEST((short_one.at(100).at == Point{2, 0, 0}));
}

BOOST_AUTO_TEST_SUITE_END()
