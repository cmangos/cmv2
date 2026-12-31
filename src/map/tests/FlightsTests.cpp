// SPDX-License-Identifier: MIT
// On a taxi: it leaves, passes above the nodes, pays, lands; who sees it; what stops it; it leaves the world on its way.
#include "map/tests/FlightsPlay.h"

#include "extract/manifest/Manifest.h"
#include "game/client/packets/Trade.h"
#include "game/client/packets/Transfer.h"
#include "game/movement/Curve.h"
#include "map/world/Controls.h"
#include "map/world/Death.h"
#include "map/world/Drives.h"
#include "map/world/Fighting.h"
#include "map/world/Moves.h"
#include "map/world/Travel.h"

#include <cm/paths/Paths.h>

#include <cmath>
#include <cstdlib>
#include <iostream>

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;

namespace
{

constexpr std::uint32_t marks = 0x00100004; // UNIT_FIELD_FLAGS
constexpr std::uint32_t gryphons_display = 6852;

float away(world::Place const& a, movement::Point const& b)
{
    return static_cast<float>(movement::distance({a.x, a.y, a.z}, b));
}

} // namespace

BOOST_AUTO_TEST_SUITE(flights)

BOOST_DATA_TEST_CASE(it_leaves_and_lands, each_version, version)
{
    Flying play{version};
    play.arrive(1);
    play.arrive(2, home_x + 20);
    play.turn();
    play.move(1, home_x, client::move_flag::forward, Opcode::MSG_MOVE_START_FORWARD);
    play.told.clear();
    play.type(1, ".taxi westfall");
    // In the order of the official servers; its fields come at the end of the turn.
    BOOST_TEST(play.names(1).starts_with("SMSG_CLIENT_CONTROL_UPDATE SMSG_CLIENT_CONTROL_UPDATE SMSG_ACTIVATETAXIREPLY SMSG_MONSTER_MOVE"), play.names(1));
    BOOST_TEST(play.control(1) == (std::vector{0, 0}), boost::test_tools::per_element());
    BOOST_TEST((client::read_taxi_reply(play.heard(1, Opcode::SMSG_ACTIVATETAXIREPLY).at(0)).value() == client::TaxiReply::leaves));
    BOOST_TEST(play.control(2).empty());
    for (Guid const guid : {1, 2})
    {
        auto const way = play.ways(guid).at(0);
        BOOST_TEST(way.guid == 1U);
        BOOST_TEST(way.flying);
        BOOST_TEST(way.points.size() == 7U); // all of the path's
        BOOST_TEST(way.from.x == home_x);
        BOOST_TEST(way.ms == movement::passing_times(way.from, way.points, 30).back());
    }
    BOOST_TEST((play.field(1, Field::UNIT_FIELD_FLAGS) & marks) == marks);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_MOUNTDISPLAYID) == gryphons_display);
    BOOST_TEST(play.money(1) == 9890);
    BOOST_TEST(world::motion_now(play.map(1), play.entity(1)).flags == 0U); // it does not run any more
    play.turn();

    // The server knows where it is and says nothing; what its client says is not heard.
    auto const way = play.ways(1).at(0);
    play.told.clear();
    play.wait(9900ms);
    auto const curve = movement::Curve::flown(way.from, 0, way.points);
    BOOST_TEST(away(play.place(1), curve.at(10'000, way.ms).at) < 0.01F);
    BOOST_TEST(play.gone(1) > 200);
    play.move(1, home_x + 5);
    BOOST_TEST(play.gone(1) > 200);
    play.turn();
    for (auto const none : {Opcode::SMSG_MONSTER_MOVE, Opcode::MSG_MOVE_HEARTBEAT, Opcode::MSG_MOVE_TELEPORT, Opcode::SMSG_CLIENT_CONTROL_UPDATE})
        BOOST_TEST((play.heard(1, none).empty() && play.heard(2, none).empty()));

    // On time, where the node is.
    play.arrive(3, home_x + 590);
    play.turn();
    auto const left = std::chrono::milliseconds{way.ms} - 10'200ms;
    play.wait(left / 100ms * 100ms);
    BOOST_TEST(play.flies(1));
    play.told.clear();
    play.turn();
    BOOST_TEST(!play.flies(1));
    BOOST_TEST(play.names(1).starts_with("SMSG_CLIENT_CONTROL_UPDATE SMSG_MONSTER_MOVE MSG_MOVE_TELEPORT_ACK"), play.names(1));
    BOOST_TEST(play.control(1) == std::vector{1}, boost::test_tools::per_element());
    BOOST_TEST(play.ways(3).at(0).points.empty()); // it stops
    auto const put = client::read_moved(play.heard(3, Opcode::MSG_MOVE_TELEPORT).at(0)).value();
    BOOST_TEST((put.movement.x == home_x + 600 && put.movement.z == home_z));
    BOOST_TEST((play.gone(1) == 600 && play.place(1).z == home_z));
    BOOST_TEST((play.field(1, Field::UNIT_FIELD_FLAGS) & marks) == 0U);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_MOUNTDISPLAYID) == 0U);
    BOOST_TEST(play.money(1) == 9890);
    BOOST_TEST(Flying::path(play.state(1)).empty());
    play.land(1);
    play.move(1, home_x + 605);
    BOOST_TEST(play.gone(1) == 605);
}

BOOST_DATA_TEST_CASE(above_a_node_the_next_path_is_paid, each_version, version)
{
    Flying play{version};
    play.arrive(1);
    play.turn();
    play.told.clear();
    play.type(1, ".taxi 12");
    auto const way = play.ways(1).at(0);
    BOOST_TEST_REQUIRE(way.points.size() == 11U); // one curve, that does not go down to the node between
    BOOST_TEST(way.points.at(5).x == home_x + 590);
    BOOST_TEST(way.points.at(6).x == home_x + 700);
    BOOST_TEST(play.lines(1).back() == std::format("{} seconds, 2 paths, 740 copper.", way.ms / 1000));
    BOOST_TEST(play.money(1) == 9890);
    BOOST_TEST(Flying::path(play.state(1)) == "0:2 1:4 2:12");
    auto const second = movement::passing_times(way.from, way.points, 30).at(6);
    play.wait(std::chrono::milliseconds{second} / 100ms * 100ms);
    BOOST_TEST(play.money(1) == 9890);
    BOOST_TEST(Flying::path(play.state(1)) == "0:2 1:4 2:12");
    play.turn();
    BOOST_TEST(play.money(1) == 9260);
    BOOST_TEST(Flying::path(play.state(1)) == "1:4 2:12");
    BOOST_TEST(play.ways(1).size() == 1U); // nothing new is told
    play.wait(30s);
    BOOST_TEST(!play.flies(1));
    BOOST_TEST(play.gone(1) == 1200);
    BOOST_TEST(play.money(1) == 9260);
}

BOOST_DATA_TEST_CASE(a_mount_ends_some_auras, each_version, version)
{
    Flying play{version};
    play.arrive(1);
    auto const has = [&](std::uint32_t spell) { return world::has_aura(play.map(1), play.entity(1), spell); };
    for (auto const spell : {id::ends_on_a_mount, id::renew})
        world::put_by_itself(play.map(1), play.entity(1), spell);
    world::settle(play.map(1), play.entity(1));
    BOOST_TEST_REQUIRE((has(id::ends_on_a_mount) && has(id::renew)));
    play.type(1, ".taxi darkshire");
    BOOST_TEST_REQUIRE(play.flies(1));
    BOOST_TEST((!has(id::ends_on_a_mount) && has(id::renew)));
}

// Nobody may frighten who flies; should it be so all the same, it is led by its fear once it landed.
BOOST_DATA_TEST_CASE(afraid_in_flight, each_version, version)
{
    Flying play{version};
    play.arrive(1);
    play.turn();
    play.type(1, ".taxi westfall");
    play.wait(5s);
    world::put_by_itself(play.map(1), play.entity(1), id::frightens);
    world::settle(play.map(1), play.entity(1));
    BOOST_TEST((play.flies(1) && !world::is_driven(play.map(1), play.entity(1))));
    BOOST_TEST(play.control(1) == (std::vector{0, 0}), boost::test_tools::per_element());
    play.wait(20s);
    BOOST_TEST((!play.flies(1) && world::is_driven(play.map(1), play.entity(1))));
    BOOST_TEST(play.gone(1) == 600);
    BOOST_TEST(play.control(1) == (std::vector{0, 0, 1, 0}), boost::test_tools::per_element());
}

// All of it is asked when it leaves; what it lacks later is not.
BOOST_DATA_TEST_CASE(what_it_cannot_pay, each_version, version)
{
    Flying play{version};
    play.arrive(1, home_x, 739);
    play.turn();
    play.type(1, ".taxi darkshire");
    BOOST_TEST(!play.flies(1));
    BOOST_TEST(play.lines(1).back() == "You cannot pay for this flight: .addmoney.");
    BOOST_TEST(play.money(1) == 739);
    BOOST_TEST(play.control(1).empty());
    for (auto const* const none : {".addmoney", ".addmoney 0", ".addmoney 5 6", ".addmoney -740", ".addmoney 9999999999", ".addmoney -9223372036854775808"})
        play.type(1, none);
    BOOST_TEST(play.money(1) == 739);
    play.type(1, ".addmoney 11");
    BOOST_TEST(play.lines(1).back() == "750 copper in all.");
    play.type(1, ".addmoney -11");
    play.type(1, ".taxi westfall");
    BOOST_TEST(play.money(1) == 629);
    play.world->remove(1);
    play.arrive(1, home_x, 740);
    play.type(1, ".taxi darkshire");
    BOOST_TEST_REQUIRE(play.flies(1));
    play.map(1).registry().get<Character>(play.entity(1)).progress.money = 5;
    play.wait(60s);
    BOOST_TEST(play.money(1) == 0);
    BOOST_TEST(play.gone(1) == 1200);
}

BOOST_DATA_TEST_CASE(who_sees_it_on_its_way, each_version, version)
{
    Flying play{version};
    play.arrive(1);
    play.arrive(2, home_x + 450);
    play.turn();
    play.told.clear();
    play.type(1, ".taxi darkshire");
    auto const way = play.ways(1).at(0);
    play.turn();
    BOOST_TEST(!play.created(2, 1).has_value());
    while (!play.created(2, 1) && play.gone(1) < 1000)
        play.turn();
    auto const seen = play.created(2, 1);
    BOOST_TEST_REQUIRE(seen.has_value());
    BOOST_TEST_REQUIRE(seen->moves);
    BOOST_TEST(play.ways(2).empty()); // its creation says it all
    BOOST_TEST(seen->path.id == way.id);
    BOOST_TEST(seen->path.duration_ms == way.ms);
    BOOST_TEST(seen->path.flying);
    BOOST_TEST(seen->path.points.size() == way.points.size() + 3);
    BOOST_TEST(seen->path.points.at(1).x == home_x);
    // As its client will draw it, it is where the server has it.
    auto const drawn = movement::Curve::through(seen->path.points).at(seen->path.passed_ms, seen->path.duration_ms);
    BOOST_TEST(away(play.place(1), drawn.at) < 0.01F);
    BOOST_TEST(std::abs(seen->movement.x - drawn.at.x) < 0.01F);
    BOOST_TEST(seen->values.at(client::slot(Field::UNIT_FIELD_MOUNTDISPLAYID)->position) == gryphons_display);
    BOOST_TEST((seen->values.at(client::slot(Field::UNIT_FIELD_FLAGS)->position) & marks) == marks);
    // Out of sight, then to one that comes into the world beside it.
    play.told.clear();
    play.wait(20s);
    BOOST_TEST(play.gone(1) > 700);
    play.arrive(3, play.place(1).x);
    auto const again = play.created(3, 1);
    BOOST_TEST_REQUIRE(again.has_value());
    BOOST_TEST_REQUIRE(again->moves);
    BOOST_TEST(again->path.passed_ms > seen->path.passed_ms + 19'000);
}

BOOST_DATA_TEST_CASE(what_is_refused_in_flight, each_version, version)
{
    Flying play{version};
    play.arrive(1, home_x, 10'000, {id::fortitude, id::duel});
    play.arrive(2, home_x + 3, 10'000, {id::fortitude, id::duel});
    play.turn();
    auto const ask_to_trade = [&](Guid who, Guid whom) {
        play.told.clear();
        play.say(who, Opcode::CMSG_INITIATE_TRADE, client::write_object_guid(whom));
        return play.heard(who, Opcode::SMSG_TRADE_STATUS).empty() ? -1 : int{play.heard(who, Opcode::SMSG_TRADE_STATUS).back().at(0)};
    };
    // Asked before it leaves: accepted in flight, it is called off.
    play.cast(2, id::duel, 1);
    play.turn();
    auto const flag = play.field(1, Field::PLAYER_DUEL_ARBITER) | std::uint64_t{play.word(1, Field::PLAYER_DUEL_ARBITER, 1)} << 32U;
    BOOST_TEST_REQUIRE(flag != 0U);
    play.type(1, ".taxi westfall");
    BOOST_TEST_REQUIRE(play.flies(1));
    play.turn();
    play.told.clear();
    play.say(1, Opcode::CMSG_DUEL_ACCEPTED, client::write_object_guid(flag));
    BOOST_TEST(play.heard(1, Opcode::SMSG_DUEL_COUNTDOWN).empty());
    BOOST_TEST(play.heard(2, Opcode::SMSG_DUEL_COMPLETE).size() == 1U);
    play.wait(5s);
    BOOST_TEST(!world::may_strike(play.map(2), play.entity(2), play.entity(1)));
    // It casts nothing, and is asked for nothing.
    play.told.clear();
    play.cast(1, id::fortitude, 1);
    BOOST_TEST(play.refused(1) == play.number(spells::CastResult::not_on_taxi));
    play.told.clear();
    play.cast(2, id::duel, 1);
    BOOST_TEST(play.refused(2) != -1);
    BOOST_TEST(play.heard(1, Opcode::SMSG_DUEL_REQUESTED).empty());
    BOOST_TEST(ask_to_trade(1, 2) == static_cast<int>(client::TradeStatus::too_far));
    BOOST_TEST(ask_to_trade(2, 1) == static_cast<int>(client::TradeStatus::too_far));
    BOOST_TEST(play.heard(1, Opcode::SMSG_TRADE_STATUS).empty());
    // Nor does it take another taxi.
    play.told.clear();
    play.type(1, ".taxi darkshire");
    BOOST_TEST(play.lines(1).back().starts_with("Not now"));
    BOOST_TEST(play.ways(1).empty());
    play.type(1, ".taxi");
    BOOST_TEST(play.heard(1, Opcode::SMSG_SHOWTAXINODES).empty());
}

// The window of a trade closes as one of the two leaves.
BOOST_DATA_TEST_CASE(its_trade_ends, each_version, version)
{
    Flying play{version};
    play.arrive(1);
    play.arrive(2, home_x + 3);
    play.turn();
    play.say(1, Opcode::CMSG_INITIATE_TRADE, client::write_object_guid(2));
    play.say(2, Opcode::CMSG_BEGIN_TRADE);
    BOOST_TEST_REQUIRE(int{play.heard(2, Opcode::SMSG_TRADE_STATUS).back().at(0)} == static_cast<int>(client::TradeStatus::open));
    play.type(1, ".taxi westfall");
    play.turn(2); // still near
    BOOST_TEST(play.gone(1) < 10);
    for (Guid const guid : {1, 2})
        BOOST_TEST(int{play.heard(guid, Opcode::SMSG_TRADE_STATUS).back().at(0)} == static_cast<int>(client::TradeStatus::cancelled));
}

BOOST_DATA_TEST_CASE(who_may_not_leave, each_version, version)
{
    Flying play{version};
    play.arrive(1);
    play.turn();
    auto const& nodes = std::array{stormwind, westfall};
    auto const why = [&](bool visited = false) { return world::flight_refusal(play.map(1), play.entity(1), {.nodes = nodes, .visited = visited}); };
    using enum client::TaxiReply;
    BOOST_TEST((why() == leaves));
    BOOST_TEST((why(true) == not_visited)); // it knows its own only
    auto& m = play.map(1);
    auto const who = play.entity(1);
    m.set(who, Field::UNIT_FIELD_MOUNTDISPLAYID, 2404, {});
    BOOST_TEST((why() == mounted));
    m.set(who, Field::UNIT_FIELD_MOUNTDISPLAYID, 0, {});
    m.registry().get<world::Auras>(who).form = 1; // a cat
    BOOST_TEST((why() == shapeshifted));
    m.registry().get<world::Auras>(who).form = 0x1C; // the shadow
    BOOST_TEST((why() == leaves));
    m.registry().get<world::Auras>(who).form = 0;
    world::hold(m, who, world::Hold::root, true);
    BOOST_TEST((why() == busy));
    world::hold(m, who, world::Hold::root, false);
    BOOST_TEST((why() == leaves));
    world::die(m, who);
    BOOST_TEST((why() == busy));
}

// By a loading screen, at the end of the first curve; it is kept on its way there too.
BOOST_DATA_TEST_CASE(to_another_map, each_version, version)
{
    Flying play{version};
    play.arrive(1);
    play.arrive(2, home_x + 1200);
    play.turn();
    play.told.clear();
    play.type(1, ".taxi ashenvale");
    auto const way = play.ways(1).at(0);
    BOOST_TEST(way.points.back().y == home_y + 300);
    play.wait(std::chrono::milliseconds{way.ms} / 100ms * 100ms);
    BOOST_TEST(play.heard(1, Opcode::SMSG_NEW_WORLD).empty());
    BOOST_TEST(play.money(1) == 9237); // the three paths: the last began before
    play.told.clear();
    play.turn();
    auto const to = client::read_new_world(play.heard(1, Opcode::SMSG_NEW_WORLD).at(0)).value();
    BOOST_TEST((to.map == 1U && to.x == 300 && to.y == 200 && to.z == 90));
    BOOST_TEST(play.control(1).empty()); // it is led still
    BOOST_TEST(play.lines(1).empty());
    BOOST_TEST(Flying::path(play.state(1)) == "2:12 3:28");
    BOOST_TEST(play.state(1).place.map_id == 1);
    play.turn(20);
    play.told.clear();
    play.arrive(3, 0);
    play.type(3, ".go 250 200 60 1");
    play.turn();
    play.say(3, Opcode::MSG_MOVE_WORLDPORT_ACK);
    play.turn();
    play.say(1, Opcode::MSG_MOVE_WORLDPORT_ACK);
    auto const names = play.names(1);
    BOOST_TEST(names.contains("SMSG_CLIENT_CONTROL_UPDATE SMSG_CLIENT_CONTROL_UPDATE SMSG_MONSTER_MOVE"), names);
    BOOST_TEST(!names.contains("SMSG_ACTIVATETAXIREPLY"));
    BOOST_TEST(play.control(1) == (std::vector{0, 0}), boost::test_tools::per_element());
    auto const self = play.created(1, 1);
    BOOST_TEST_REQUIRE(self.has_value());
    BOOST_TEST(!self->moves); // told after its creation, never in it
    BOOST_TEST(self->values.at(client::slot(Field::UNIT_FIELD_MOUNTDISPLAYID)->position) == gryphons_display);
    auto const rest = play.ways(1).at(0);
    BOOST_TEST(rest.points.size() == 3U);
    BOOST_TEST(rest.ms == movement::passing_times({300, 200, 90}, rest.points, 30).back());
    play.turn();
    BOOST_TEST(play.created(3, 1)->moves);
    play.wait(std::chrono::milliseconds{rest.ms} + 200ms);
    BOOST_TEST(!play.flies(1));
    BOOST_TEST((play.place(1).x == 100 && play.place(1).y == 200 && play.place(1).z == 30));
    BOOST_TEST(play.money(1) == 9237);
    BOOST_TEST(play.control(1).back() == 1);
}

BOOST_DATA_TEST_CASE(it_logs_out_and_comes_back, each_version, version)
{
    Flying play{version};
    play.arrive(1);
    play.turn();
    play.type(1, ".taxi darkshire");
    play.wait(5s);
    play.demote(1);
    play.told.clear();
    play.say(1, Opcode::CMSG_LOGOUT_REQUEST);
    BOOST_TEST((play.heard(1, Opcode::SMSG_LOGOUT_RESPONSE).at(0) == client::write_logout_response(0, true)));
    auto who = play.state(1);
    BOOST_TEST(Flying::path(who) == "0:2 1:4 2:12");
    auto const there = play.place(1);
    BOOST_TEST(who.place.pos_x == there.x);
    BOOST_TEST(who.place.pos_z == there.z);
    play.turn();
    BOOST_TEST_REQUIRE(play.world->size() == 0U); // at once

    // On from there, but to the next node, by the whole end of the path; not paid again.
    play.arrive(2, there.x + 20);
    play.turn(30);
    play.told.clear();
    play.enter(who);
    auto const names = play.names(1);
    BOOST_TEST(names.contains("SMSG_CLIENT_CONTROL_UPDATE SMSG_CLIENT_CONTROL_UPDATE SMSG_MONSTER_MOVE"), names);
    auto const self = play.created(1, 1);
    BOOST_TEST_REQUIRE(self.has_value());
    BOOST_TEST(!self->moves);
    BOOST_TEST((self->values.at(client::slot(Field::UNIT_FIELD_FLAGS)->position) & marks) == marks);
    BOOST_TEST(self->values.at(client::slot(Field::UNIT_FIELD_MOUNTDISPLAYID)->position) == gryphons_display);
    auto const rest = play.ways(1).at(0);
    BOOST_TEST(rest.from.x == there.x);
    BOOST_TEST(rest.points.size() == 4U);
    BOOST_TEST(rest.points.front().x == home_x + 300);
    BOOST_TEST(rest.points.back().z == home_z + 1);
    BOOST_TEST(rest.ms == movement::passing_times(rest.from, rest.points, 30).back());
    BOOST_TEST(play.money(1) == 9890);
    BOOST_TEST(Flying::path(play.state(1)) == "0:2 1:4");
    play.turn();
    BOOST_TEST_REQUIRE(play.created(2, 1).has_value());
    BOOST_TEST(play.created(2, 1)->moves);
    play.wait(std::chrono::milliseconds{rest.ms} + 100ms);
    BOOST_TEST(!play.flies(1));
    BOOST_TEST(play.gone(1) == 600);
    BOOST_TEST(play.money(1) == 9890);
    BOOST_TEST(Flying::path(play.state(1)).empty());
}

// Beyond a node: it never went by the first points of the path it is on.
BOOST_DATA_TEST_CASE(it_comes_back_on_a_later_path, each_version, version)
{
    Flying play{version};
    play.arrive(1);
    play.turn();
    play.type(1, ".taxi ashenvale");
    auto const way = play.ways(1).at(0);
    auto const second = movement::passing_times(way.from, way.points, 30).at(6);
    play.wait(std::chrono::milliseconds{second} + 100ms);
    BOOST_TEST_REQUIRE(Flying::path(play.state(1)) == "1:4 2:12 3:28");
    auto const money = play.money(1);
    come_back(play, 1);
    BOOST_TEST(play.ways(1).at(0).points.front().x == home_x + 900);
    BOOST_TEST(Flying::path(play.state(1)) == "1:4 2:12");
    come_back(play, 1); // again
    BOOST_TEST(play.ways(1).at(0).points.front().x == home_x + 900);
    play.wait(40s);
    BOOST_TEST(play.gone(1) == 1200);
    BOOST_TEST(play.money(1) == money);
}

// A path that goes twice by the same line: the first time is what it left out, by what its realm says of it.
BOOST_DATA_TEST_CASE(it_comes_back_beyond_what_it_left_out, each_version, version)
{
    Flying play{version};
    auto const all = small_flights();
    auto first = *all.path(stormwind, westfall);
    auto second = *all.path(westfall, darkshire);
    auto const at = [](float x, float y) { return gamedata::FlightPoint{0, {home_x + x, home_y + y, home_z + 60}}; };
    second.points = {at(600, 0), at(900, 0), at(900, 40), at(700, 0), at(900, 0), at(1200, 0)};
    play.shared_tables->set_flights(version, gamedata::Flights{{*all.node(stormwind), *all.node(westfall), *all.node(darkshire)}, {first, second}});
    auto game = rules::original_game(version);
    game.junctions[second.id] = {.from_start = 3, .from_end = 1};
    play.world->set_game(std::make_shared<rules::Game const>(std::move(game)));
    play.arrive(1);
    play.turn();
    play.type(1, ".taxi darkshire");
    while (play.flies(1) && play.gone(1) < 760)
        play.turn();
    BOOST_TEST_REQUIRE(Flying::path(play.state(1)) == "1:4 2:12");
    come_back(play, 1);
    auto const rest = play.ways(1).at(0).points;
    BOOST_TEST(rest.size() == 2U);
    BOOST_TEST(rest.front().x == home_x + 900);
}

// It leaves the world behind the loading screen, or on the other map: it flies on there.
BOOST_DATA_TEST_CASE(it_comes_back_on_the_other_map, each_version * boost::unit_test::data::make({false, true}), version, there)
{
    Flying play{version};
    play.arrive(1, home_x + 1200);
    play.turn();
    play.type(1, ".taxi 28");
    while (play.heard(1, Opcode::SMSG_NEW_WORLD).empty() && play.flies(1))
        play.turn();
    BOOST_TEST_REQUIRE(play.flies(1));
    if (there)
    {
        play.say(1, Opcode::MSG_MOVE_WORLDPORT_ACK);
        play.wait(4s); // 120 yards
    }
    come_back(play, 1);
    auto const rest = play.ways(1).at(0);
    BOOST_TEST(rest.points.size() == (there ? 1U : 2U));
    play.wait(15s);
    BOOST_TEST(!play.flies(1));
    BOOST_TEST((play.place(1).x == 100 && play.map(1).key().map == 1U));
    BOOST_TEST(play.money(1) == 9977);
}

// And before it: the whole crossing is ahead.
BOOST_DATA_TEST_CASE(it_comes_back_before_the_crossing, each_version, version)
{
    Flying play{version};
    play.arrive(1, home_x + 1200);
    play.turn();
    play.type(1, ".taxi 28");
    play.wait(3s);
    come_back(play, 1);
    while (play.heard(1, Opcode::SMSG_NEW_WORLD).empty() && play.flies(1))
        play.turn();
    BOOST_TEST_REQUIRE(play.flies(1));
    play.say(1, Opcode::MSG_MOVE_WORLDPORT_ACK);
    play.wait(20s);
    BOOST_TEST((play.place(1).x == 100 && play.map(1).key().map == 1U));
}

// As it is without tables for it at the store: nothing of its way is written, that would be refused with all the rest. It comes back at the next node.
BOOST_DATA_TEST_CASE(where_its_way_is_not_kept, each_version, version)
{
    Flying play{version};
    world::shared_of(*play.world).rules.flights_kept = false;
    play.arrive(1);
    play.turn();
    play.type(1, ".taxi learn all");
    BOOST_TEST(world::knows_node(play.map(1), play.entity(1), darkshire));
    play.type(1, ".taxi ashenvale");
    play.wait(5s);
    auto const kept = play.state(1);
    BOOST_TEST(kept.rows.character_taxi_path.empty());
    BOOST_TEST(kept.rows.character_taxi_node.empty());
    BOOST_TEST((kept.place.map_id == 0 && kept.place.pos_x == home_x + 600 && kept.place.pos_z == home_z));
    BOOST_TEST(play.flies(1));
    while (play.heard(1, Opcode::SMSG_NEW_WORLD).empty() && play.flies(1))
        play.turn();
    BOOST_TEST((play.state(1).place.map_id == 1 && play.state(1).place.pos_x == 100)); // behind the loading screen
    play.world->remove(1);
    play.told.clear();
    play.enter(kept);
    BOOST_TEST(!play.flies(1));
    BOOST_TEST(play.control(1).empty());
    BOOST_TEST(play.gone(1) == 600);
    BOOST_TEST(world::knows_node(play.map(1), play.entity(1), stormwind));
    BOOST_TEST(!world::knows_node(play.map(1), play.entity(1), darkshire));
}

// The client's data went, or changed: it must not fall from there.
BOOST_DATA_TEST_CASE(nobody_knows_its_way_any_more, each_version, version)
{
    Flying play{version};
    play.arrive(1);
    play.turn();
    play.type(1, ".taxi westfall");
    play.wait(5s);
    auto who = play.state(1);
    auto& sheet = *who.rows.character_sheet;
    sheet.home_map_id = 0;
    sheet.home_x = home_x + 77;
    sheet.home_y = home_y;
    sheet.home_z = home_z;
    play.world->remove(1);
    for (bool const some : {true, false})
    {
        auto const all = small_flights();
        play.shared_tables->set_flights(version, some ? gamedata::Flights{{*all.node(stormwind), *all.node(westfall)}, {}} : gamedata::Flights{});
        play.told.clear();
        play.enter(who);
        BOOST_TEST(!play.flies(1));
        BOOST_TEST(play.gone(1) == (some ? 600 : 77));
        BOOST_TEST(play.control(1).empty());
        BOOST_TEST((play.field(1, Field::UNIT_FIELD_FLAGS) & marks) == 0U);
        BOOST_TEST(Flying::path(play.state(1)).empty());
        play.world->remove(1);
    }
}

BOOST_DATA_TEST_CASE(what_breaks_it_off, each_version, version)
{
    Flying play{version};
    play.arrive(1);
    play.arrive(2, home_x + 100);
    play.turn();
    auto const over = [&](Guid guid) {
        BOOST_TEST(!play.flies(guid));
        BOOST_TEST(play.control(guid).back() == 1);
        BOOST_TEST(play.field(guid, Field::UNIT_FIELD_MOUNTDISPLAYID) == 0U);
        BOOST_TEST((play.field(guid, Field::UNIT_FIELD_FLAGS) & marks) == 0U);
        BOOST_TEST(Flying::path(play.state(guid)).empty());
    };
    auto const fly = [&] {
        play.type(1, ".taxi westfall");
        BOOST_TEST_REQUIRE(play.flies(1));
        play.wait(4s);
        play.told.clear();
    };
    // Sent elsewhere on its map.
    fly();
    play.type(1, std::format(".go {} {} {}", home_x + 3, home_y, home_z));
    over(1);
    BOOST_TEST(play.gone(1) == 3);
    BOOST_TEST(play.names(1).starts_with("SMSG_CLIENT_CONTROL_UPDATE SMSG_MONSTER_MOVE MSG_MOVE_TELEPORT_ACK"), play.names(1));
    play.wait(30s);
    BOOST_TEST(play.gone(1) == 3);
    // Put at the next node.
    fly();
    play.type(1, ".taxi stop");
    over(1);
    BOOST_TEST(play.gone(1) == 600);
    play.type(1, ".taxi stop");
    BOOST_TEST(play.lines(1).back() == "You are not flying.");
    // Refused: it flies on.
    play.type(1, std::format(".go {} {} {}", home_x, home_y, home_z));
    fly();
    play.type(1, ".go 1 1 1 999");
    BOOST_TEST(play.flies(1));
    // To another map.
    play.type(1, ".go 1 2 3 1");
    over(1);
    play.turn();
    play.say(1, Opcode::MSG_MOVE_WORLDPORT_ACK);
    BOOST_TEST(play.place(1).x == 1);
    BOOST_TEST(!play.flies(1));
    play.type(1, std::format(".go {} {} {} 0", home_x, home_y, home_z));
    play.turn();
    play.say(1, Opcode::MSG_MOVE_WORLDPORT_ACK);
    // It dies there, in the air: it stops, before it is nailed down.
    fly();
    world::die(play.map(1), play.entity(1));
    over(1);
    BOOST_TEST(play.gone(1) > 60);
    BOOST_TEST(play.names(1).starts_with("SMSG_CLIENT_CONTROL_UPDATE SMSG_MONSTER_MOVE SMSG_FORCE_MOVE_ROOT"), play.names(1));
}

BOOST_AUTO_TEST_CASE(where_it_is_along_its_points)
{
    std::vector<movement::Point> const points{{0, 0, 0}, {10, 0, 0}, {20, 0, 0}, {20, 10, 0}, {10, 10, 0}, {10, 1, 0}};
    BOOST_TEST(world::next_point({3, 1, 0}, points, 0) == 1U);
    BOOST_TEST(world::next_point({12, -1, 0}, points, 0) == 2U);
    BOOST_TEST(world::next_point({19, 5, 0}, points, 0) == 3U);
    BOOST_TEST(world::next_point({8, -3, 0}, points, 1) == 2U); // it passed the second
    BOOST_TEST(world::next_point({10, 0.9F, 0}, points, 2) == 5U);
    BOOST_TEST(world::next_point({50, 50, 0}, points, 9) == 5U);
    BOOST_TEST(world::next_point({50, 50, 0}, std::span{points}.first(1), 0) == 0U);
    BOOST_TEST(world::next_point({50, 50, 0}, {}, 0) == 0U);
}

namespace
{

std::shared_ptr<Tables> real_tables(Expansion version)
{
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    if (where == nullptr || !extract::find_part(paths::from_utf8(where), version, extract::parts::database))
        return nullptr;
    static std::shared_ptr<Tables const> const all = Tables::read(paths::from_utf8(where)); // slow
    return std::const_pointer_cast<Tables>(all);
}

} // namespace

// By the clients' paths: from Ironforge, above Stormwind, to the Blasted Lands. And, in 3.3.5a, how two flights of the official servers went on after a logout.
BOOST_DATA_TEST_CASE(on_the_paths_of_the_clients, each_version, version)
{
    auto const tables = real_tables(version);
    if (tables == nullptr)
    {
        BOOST_TEST_MESSAGE("CM_REAL_CLIENT_DATA is not set: passed over");
        return;
    }
    Flying play{version};
    play.shared_tables = tables;
    play.open();
    play.keep_flights();
    play.arrive(1);
    play.type(1, ".go -4821.26 -1155.07 502.21"); // Ironforge
    play.turn();
    play.told.clear();
    BOOST_TEST((world::take_off(play.map(1), play.entity(1), {.nodes = std::array{6U, 2U, 45U}, .visited = false}) == client::TaxiReply::leaves));
    auto const way = play.ways(1).at(0);
    BOOST_TEST(way.points.size() == 92U);
    BOOST_TEST(std::abs(static_cast<int>(way.ms) - 372'903) < 200, way.ms);
    // Wherever it leaves the world, it goes on by the point it was to pass next.
    auto const times = movement::passing_times(way.from, way.points, 30);
    int came_back = 0;
    int by_another = 0;
    float farthest = 0;
    auto last = play.place(1);
    for (int turns = 1; play.flies(1); ++turns)
    {
        play.turn();
        if (turns % 23 == 0 && play.flies(1))
        {
            auto who = play.state(1);
            who.identity.guid = 9;
            play.told.clear();
            play.enter(std::move(who));
            auto const next = way.points.at(static_cast<std::size_t>(std::ranges::upper_bound(times, static_cast<std::uint32_t>(turns * 100)) - times.begin()));
            auto const to = play.ways(9).at(0).points.front();
            ++came_back;
            by_another += to == next ? 0 : 1;
            // Else by the one before or after, that it is about to pass or has just passed; or by one that it left out, between two paths.
            auto const at = std::ranges::find(way.points, to);
            BOOST_TEST((at == way.points.end() || std::abs(std::ranges::find(way.points, next) - at) <= 1), turns);
            play.world->remove(9);
        }
        if (play.flies(1))
            farthest = std::max(farthest, away(last, {play.place(1).x, play.place(1).y, play.place(1).z}));
        last = play.place(1);
    }
    BOOST_TEST_MESSAGE(link::to_string(version) << ": came back " << came_back << " times, " << by_another << " by the point before or after");
    BOOST_TEST(came_back > 150);
    BOOST_TEST(by_another <= came_back / 10);
    BOOST_TEST(farthest < 6); // 3 yards a turn; a curve is longer than its chords
    BOOST_TEST(away(last, tables->flights(version).node(45)->at) < 0.01F);

    if (version != Expansion::wotlk)
        return;
    struct Seen
    {
        std::uint32_t map;
        std::array<float, 3> at;
        std::vector<std::int32_t> nodes;
        std::size_t points;
        std::uint32_t ms;
    };
    for (auto const& one : {Seen{0, {-5386.62548828125F, -697.9422607421875F, 455.19195556640625F}, {6, 2, 45}, 50, 182'513},
             Seen{1, {6345.83642578125F, -4734.15625F, 794.595703125F}, {52, 64, 32}, 13, 151'270}})
    {
        auto who = Flying::character(5, priest);
        who.progress.played_total = 100; // the film of its race is over
        who.progress.health = 100;
        who.place.map_id = static_cast<std::int32_t>(one.map);
        who.place.pos_x = one.at[0];
        who.place.pos_y = one.at[1];
        who.place.pos_z = one.at[2];
        for (std::int16_t step = 0; auto const node : one.nodes)
            who.rows.character_taxi_path.push_back({.step = step++, .node_id = node});
        play.told.clear();
        play.enter(std::move(who));
        auto const rest = play.ways(5).at(0);
        BOOST_TEST(rest.points.size() == one.points);
        BOOST_TEST(std::abs(static_cast<int>(rest.ms) - static_cast<int>(one.ms)) <= 1, rest.ms);
        play.world->remove(5);
    }
}

// What a turn costs when many fly, said in the output; the time itself is not judged.
BOOST_AUTO_TEST_CASE(two_hundred_in_flight)
{
    Flying play{Expansion::wotlk};
    constexpr Guid many = 200;
    for (Guid guid = 1; guid <= many; ++guid)
        play.arrive(guid, home_x + static_cast<float>(guid % 20));
    play.turn(2);
    auto const measured = [&](char const* what) {
        play.told.clear();
        std::vector<double> ms;
        for (int i = 0; i < 100; ++i)
        {
            auto const from = std::chrono::steady_clock::now();
            play.turn();
            ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count());
        }
        std::ranges::sort(ms);
        std::cout << std::format("{:<40} median {:7.3f} ms, longest {:7.3f} ms\n", what, ms[ms.size() / 2], ms.back());
    };
    measured("200 that stand, 10 s");
    for (Guid guid = 1; guid <= many; ++guid)
        play.type(guid, ".taxi darkshire");
    play.turn();
    BOOST_TEST_REQUIRE(play.flies(many));
    measured("the same in flight, all seen by all, 10 s");
    std::size_t told = 0;
    for (auto const& one : play.told)
        told += one.opcode == Opcode::SMSG_MONSTER_MOVE || one.opcode == Opcode::SMSG_UPDATE_OBJECT ? 1U : 0U;
    BOOST_TEST(told == 0U);
}

BOOST_AUTO_TEST_SUITE_END()
