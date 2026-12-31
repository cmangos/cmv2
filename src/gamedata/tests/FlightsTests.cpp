// SPDX-License-Identifier: MIT
// The flights, on a small world invented here; and on the clients' data, where one has them (CM_REAL_CLIENT_DATA).
#include "game/movement/Curve.h"
#include "gamedata/Flights.h"
#include "gamedata/TextTable.h"
#include "gamedata/tests/DataFixture.h"

#include <cm/paths/Paths.h>

#include <boost/test/unit_test.hpp>

#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

using namespace cm::gamedata;
using namespace cm::gamedata::test;
using cm::link::Faction;
using Nodes = std::vector<std::uint32_t>;

namespace
{

constexpr std::uint32_t gryphon = 541;
constexpr std::uint32_t wind_rider = 2224;

// Five masters in a row, 100 yards from each other, and one of the Horde nearer; the last is on another map. 7: the end of a ship's way.
Flights small_world()
{
    std::vector<FlightNode> const nodes{{1, 0, {0, 0, 0}, wind_rider, gryphon}, {2, 0, {100, 0, 0}, 0, gryphon}, {3, 0, {200, 0, 0}, wind_rider, gryphon}, {4, 0, {300, 0, 0}, 19917, 0},
        {5, 530, {0, 0, 0}, wind_rider, gryphon}, {6, 0, {100, 50, 0}, wind_rider, 0}, {7, 0, {150, 0, 0}, 0, 0}};
    auto const path = [&](std::uint32_t id, std::uint32_t from, std::uint32_t to, std::uint32_t price, std::vector<FlightPoint> points) {
        return FlightPath{.id = id, .from = from, .to = to, .price = price, .points = std::move(points)};
    };
    return Flights{nodes, {
        path(10, 1, 2, 110, {{0, {0, 0, 5}}, {0, {10, 0, 10}}, {0, {50, 0, 30}}, {0, {75, 0, 20}}, {0, {95, 0, 10}}, {0, {100, 0, 0}}}),
        path(11, 2, 3, 200, {{0, {100, 0, 5}}, {0, {110, 0, 10}}, {0, {150, 90, 30}}, {0, {200, 0, 0}}}),
        path(12, 1, 6, 5, {{0, {0, 0, 5}}, {0, {100, 50, 0}}}),
        path(13, 6, 3, 5, {{0, {100, 50, 0}}, {0, {200, 0, 0}}}),
        path(14, 3, 5, 630, {{0, {200, 0, 0}}, {0, {200, 40, 60}}, {530, {-60, 0, 60}}, {530, {0, 0, 0}}}),
        path(15, 3, 4, 40, {{0, {200, 0, 0}}, {0, {300, 0, 0}}}),
        path(16, 1, 2, 1, {{0, {0, 0, 0}}}), // another one between the same two
        path(17, 2, 7, 1, {{0, {100, 0, 0}}, {0, {150, 0, 0}}}),
        path(18, 7, 4, 1, {{0, {150, 0, 0}}, {0, {300, 0, 0}}}),
        path(19, 5, 1, 1, {}),
    }};
}

bool everywhere(std::uint32_t) { return true; }

} // namespace

BOOST_AUTO_TEST_SUITE(flights)

BOOST_AUTO_TEST_CASE(whom_a_master_serves)
{
    auto const world = small_world();
    BOOST_TEST((Flights::serves(*world.node(1), Faction::alliance) && Flights::serves(*world.node(1), Faction::horde)));
    BOOST_TEST((Flights::serves(*world.node(2), Faction::alliance) && !Flights::serves(*world.node(2), Faction::horde)));
    BOOST_TEST((!Flights::serves(*world.node(6), Faction::alliance) && Flights::serves(*world.node(6), Faction::horde)));
    // Of a creature that is of neither side for the clients: they show it to both.
    BOOST_TEST((Flights::serves(*world.node(4), Faction::alliance) && Flights::serves(*world.node(4), Faction::horde)));
    BOOST_TEST((!Flights::serves(*world.node(7), Faction::alliance) && !Flights::serves(*world.node(7), Faction::horde)));
    BOOST_TEST(Flights::mount(*world.node(1), Faction::alliance) == gryphon);
    BOOST_TEST(Flights::mount(*world.node(1), Faction::horde) == wind_rider);
    BOOST_TEST(Flights::mount(*world.node(4), Faction::alliance) == 19917U);
    BOOST_TEST(Flights::mount(*world.node(7), Faction::alliance) == 0U);

    BOOST_TEST(world.nearest(0, {90, 45, 0}, Faction::horde, 30)->id == 6U);
    BOOST_TEST(world.nearest(0, {90, 45, 0}, Faction::alliance, 1000)->id == 2U);
    BOOST_TEST(world.nearest(0, {90, 45, 0}, Faction::alliance, 30) == nullptr);
    BOOST_TEST(world.nearest(1, {90, 45, 0}, Faction::alliance, 1e6) == nullptr);
    BOOST_TEST(world.nearest(0, {150, 0, 0}, Faction::alliance, 10) == nullptr); // where a ship ends its way
}

BOOST_AUTO_TEST_CASE(the_way_from_node_to_node)
{
    auto const world = small_world();
    BOOST_TEST((world.route(1, 2, Faction::alliance, everywhere) == Nodes{1, 2}));
    BOOST_TEST(world.path(1, 2)->id == 10U); // the first of the two
    BOOST_TEST((world.route(1, 3, Faction::alliance, everywhere) == Nodes{1, 2, 3})); // the other way is shorter, but of the Horde
    BOOST_TEST((world.route(1, 3, Faction::horde, everywhere) == Nodes{1, 6, 3}));
    BOOST_TEST((world.route(1, 5, Faction::alliance, everywhere) == Nodes{1, 2, 3, 5}));
    BOOST_TEST((world.route(2, 4, Faction::alliance, everywhere) == Nodes{2, 3, 4})); // not by the ship's
    BOOST_TEST(world.route(1, 3, Faction::alliance, [](std::uint32_t node) { return node != 2; }).empty());
    BOOST_TEST(world.route(1, 2, Faction::alliance, [](std::uint32_t node) { return node != 2; }).empty());
    BOOST_TEST((world.route(1, 2, Faction::alliance, [](std::uint32_t node) { return node != 1; }) == Nodes{1, 2})); // it stands there
    BOOST_TEST(world.route(1, 1, Faction::alliance, everywhere).empty());
    BOOST_TEST(world.route(1, 99, Faction::alliance, everywhere).empty());
    BOOST_TEST(world.route(99, 1, Faction::alliance, everywhere).empty());
    BOOST_TEST(world.route(4, 1, Faction::alliance, everywhere).empty());
    BOOST_TEST(Flights{}.route(1, 2, Faction::alliance, everywhere).empty());
}

BOOST_AUTO_TEST_CASE(a_flight_of_one_path_and_of_several)
{
    auto const world = small_world();
    FlightJunctions const known{{11, {.from_start = 2, .from_end = 1}}, {14, {.from_start = 1, .from_end = 1}}};
    auto const direct = world.course(Nodes{1, 2}, known);
    BOOST_TEST_REQUIRE(direct.has_value());
    BOOST_TEST((direct->legs.size() == 1U && direct->stages.size() == 1U));
    BOOST_TEST(direct->legs[0].points.size() == 6U); // all of them

    auto const longer = world.course(Nodes{1, 2, 3, 5}, known);
    BOOST_TEST_REQUIRE(longer.has_value());
    BOOST_TEST_REQUIRE(longer->legs.size() == 2U);
    BOOST_TEST((longer->legs[0].map == 0U && longer->legs[1].map == 530U));
    // Of the first, that no table has: but the last two, less than 20 yards from the node. Of the second, one point alone. Of the last, but its first.
    BOOST_TEST((longer->legs[0].points == std::vector<cm::movement::Point>{{0, 0, 5}, {10, 0, 10}, {50, 0, 30}, {75, 0, 20}, {150, 90, 30}, {200, 40, 60}}));
    BOOST_TEST((longer->legs[1].points == std::vector<cm::movement::Point>{{-60, 0, 60}, {0, 0, 0}}));
    BOOST_TEST_REQUIRE(longer->stages.size() == 3U);
    BOOST_TEST((longer->stages[0].price == 110U && longer->stages[0].point == 0U && longer->stages[0].to == 2U && longer->stages[0].path == 10U));
    BOOST_TEST((longer->stages[1].price == 200U && longer->stages[1].point == 4U && longer->stages[1].leg == 0U));
    BOOST_TEST((longer->stages[2].price == 630U && longer->stages[2].point == 5U && longer->stages[2].leg == 0U && longer->stages[2].to == 5U));

    // A path left without any point: one stays.
    auto const none_left = world.course(Nodes{1, 2, 3, 5}, {{11, {.from_start = 3, .from_end = 3}}, {10, {.from_start = 0, .from_end = 900}}, {14, {.from_start = 900, .from_end = 0}}});
    BOOST_TEST_REQUIRE(none_left.has_value());
    BOOST_TEST_REQUIRE(none_left->stages.size() == 3U);
    BOOST_TEST((none_left->stages[2].leg == 1U && none_left->legs[1].points.size() == 1U));

    BOOST_TEST(!world.course(Nodes{1}, known).has_value());
    BOOST_TEST(!world.course(Nodes{1, 3}, known).has_value());
    BOOST_TEST(!world.course(Nodes{5, 1}, known).has_value()); // without points
}

BOOST_AUTO_TEST_CASE(what_is_paid)
{
    BOOST_TEST(flight_price(110, 0) == 110U);
    BOOST_TEST(flight_price(110, 0.05F) == 104U); // 104.5
    BOOST_TEST(flight_price(330, 0.05F) == 314U); // 313.5
    BOOST_TEST(flight_price(630, 0.1F) == 567U);
    BOOST_TEST(flight_price(630, 0.2F) == 504U);
    BOOST_TEST(flight_price(0, 0.2F) == 0U);
    BOOST_TEST(flight_price(100, 5) == 0U);
}

BOOST_AUTO_TEST_CASE(read_from_the_clients_data)
{
    Data const data;
    for (auto const version : versions)
    {
        data.add("dbc_taxi_nodes", version, {{{"ID", 2}, {"ContinentID", 0}, {"Pos_0", -8840.5}, {"Pos_1", 489.5}, {"Pos_2", 109.5}, {"MountCreatureID_1", 541}},
            {{"ID", 6}, {"ContinentID", 0}, {"Pos_0", -4821.0}, {"MountCreatureID_1", 541}}});
        data.add("dbc_taxi_path", version, {{{"ID", 12}, {"FromTaxiNode", 6}, {"ToTaxiNode", 2}, {"Cost", 50}}, {{"ID", 9}, {"FromTaxiNode", 2}, {"ToTaxiNode", std::int64_t{0xFFFFFFFF}}}});
        // Another path's between them, and not in their order.
        data.add("dbc_taxi_path_node", version, {{{"ID", 1}, {"PathID", 12}, {"NodeIndex", 1}, {"Loc_0", 5.0}}, {{"ID", 2}, {"PathID", 40}, {"Loc_0", 9.0}},
            {{"ID", 3}, {"PathID", 12}, {"NodeIndex", 0}, {"Loc_0", 1.5}, {"Loc_1", 2.5}, {"Loc_2", 3.5}}, {{"ID", 4}, {"PathID", 12}, {"NodeIndex", 2}, {"ContinentID", 530}, {"Loc_0", 7.0}}});
        auto client = data.open(version);
        BOOST_TEST_REQUIRE(client.has_value());
        auto const world = Flights::read(*client);
        BOOST_TEST_REQUIRE(world.has_value(), (world ? "" : world.error()));
        BOOST_TEST((world->nodes().size() == 2U && world->node(2)->alliance_mount == gryphon && world->node(2)->horde_mount == 0U && world->node(2)->at.x == -8840.5F));
        auto const* const path = world->path(6, 2);
        BOOST_TEST_REQUIRE(path != nullptr);
        BOOST_TEST((path->id == 12U && path->price == 50U));
        BOOST_TEST_REQUIRE(path->points.size() == 3U);
        BOOST_TEST((path->points[0].at == cm::movement::Point{1.5F, 2.5F, 3.5F} && path->points[1].at.x == 5.0F && path->points[2].map == 530U));
        BOOST_TEST(path->yards < 10);
        BOOST_TEST(world->path(9)->points.empty());
    }
}

// On the clients' data: the flights the official servers gave, as they were seen, with the table of the program.
BOOST_AUTO_TEST_CASE(the_flights_of_the_official_servers)
{
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    if (where == nullptr)
    {
        BOOST_TEST_MESSAGE("CM_REAL_CLIENT_DATA is not set: passed over");
        return;
    }
    auto const root = cm::paths::from_utf8(where);
    auto const tables = read_flight_junctions(text::content(cm::paths::from_utf8(CM_TABLES) / "flight_junctions.txt").value());
    auto const mounts = read_flight_mounts(text::content(cm::paths::from_utf8(CM_TABLES) / "flight_mounts.txt").value());
    BOOST_TEST_REQUIRE(tables.has_value(), (tables ? "" : tables.error()));
    BOOST_TEST_REQUIRE(mounts.has_value(), (mounts ? "" : mounts.error()));
    for (auto const version : versions)
        BOOST_TEST_CONTEXT(cm::link::to_string(version))
        {
            auto client = ClientData::open(root, version);
            BOOST_TEST_REQUIRE(client.has_value(), (client ? "" : client.error()));
            auto const world = Flights::read(*client);
            BOOST_TEST_REQUIRE(world.has_value(), (world ? "" : world.error()));
            auto const& junctions = tables->at(static_cast<std::size_t>(version));
            for (auto const& [path, one] : junctions)
            {
                BOOST_TEST_REQUIRE(world->path(path) != nullptr, path);
                BOOST_TEST(std::size_t{one.from_start} + one.from_end < world->path(path)->points.size(), path);
            }
            for (auto const& [id, node] : world->nodes())
                for (auto const creature : {node.horde_mount, node.alliance_mount})
                    BOOST_TEST((creature == 0 || mounts->at(static_cast<std::size_t>(version)).contains(creature)), id << ": " << creature);
        }
    auto client = ClientData::open(root, Expansion::wotlk);
    auto const world = Flights::read(*client).value();
    struct Seen
    {
        Nodes nodes;
        cm::movement::Point from;
        std::size_t points;
        std::uint32_t duration_ms;
    };
    for (auto const& one : {
             Seen{{6, 2, 45}, {-4821.26025F, -1155.06799F, 502.210052F}, 92, 372903},
             Seen{{128, 117}, {-1830.94128F, 5301.4375F, -12.4277706F}, 15, 83896},
             Seen{{7, 6, 74, 71, 5, 12}, {-3792.70288F, -783.86084F, 9.18934727F}, 55, 306947},
             Seen{{310, 294, 244, 253, 255}, {5816.43262F, 455.388153F, 658.76062F}, 67, 392662},
             Seen{{315, 67, 6, 74, 2}, {2351.41455F, -5667.25146F, 382.244537F}, 80, 573091},
             Seen{{2, 6, 7}, {-8837.88867F, 489.094177F, 109.610519F}, 53, 285777},
             Seen{{340, 310, 337}, {8478.58008F, 890.923096F, 547.293152F}, 43, 184773},
             Seen{{322, 324, 323}, {7312.89746F, -2615.18872F, 814.846619F}, 45, 131972},
             Seen{{101, 117, 128}, {198.631134F, 4241.29102F, 121.774536F}, 28, 177753},
             Seen{{2, 71}, {-8837.41992F, 488.800049F, 109.609909F}, 27, 152918},
             Seen{{128, 99}, {-1832.58386F, 5302.29199F, -12.4281368F}, 27, 131279},
             Seen{{33, 37}, {2681.76758F, 1466.88562F, 233.488525F}, 25, 126984}})
    {
        auto const course = world.course(one.nodes, tables->at(2));
        BOOST_TEST_REQUIRE(course.has_value());
        auto const& points = course->legs.at(0).points;
        BOOST_TEST(points.size() == one.points, one.nodes.front() << " to " << one.nodes.back() << ": " << points.size());
        auto const took = cm::movement::passing_times(one.from, points, 30).back();
        BOOST_TEST((took == one.duration_ms || took + 1 == one.duration_ms), one.nodes.front() << " to " << one.nodes.back() << ": " << took);
        auto const route = [&](Faction side) { return world.route(one.nodes.front(), one.nodes.back(), side, [&](std::uint32_t node) { return std::ranges::contains(one.nodes, node); }); };
        BOOST_TEST((route(Faction::alliance) == one.nodes || route(Faction::horde) == one.nodes));
    }
}

BOOST_AUTO_TEST_SUITE_END()
