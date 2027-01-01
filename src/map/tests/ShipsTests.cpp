// SPDX-License-Identifier: MIT
// The ships: who sees them, who is aboard, who crosses.
#include "map/tests/Partings.h"
#include "map/tests/ShipsPlay.h"

#include "extract/manifest/Manifest.h"
#include "terrain/TerrainFile.h"

#include <cm/paths/Paths.h>

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <memory>
#include <set>

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;
using world::Place;
namespace f = client::move_flag;

namespace
{

constexpr Place on_deck{.x = 3, .y = -2, .z = deck, .orientation = 1};
constexpr Place beside{.x = 5, .y = 2, .z = deck, .orientation = 2};

bool same(Place const& a, Place const& b, float most = 0.01F)
{
    return world::within(a, b, most) && std::abs(std::remainder(a.orientation - b.orientation, 6.2831853F)) < 0.01F;
}

} // namespace

BOOST_AUTO_TEST_SUITE(ships)

BOOST_DATA_TEST_CASE(it_is_where_it_should_be_for_these_tests, each_version, version)
{
    Sailors play{version};
    BOOST_TEST(play.ship().path.stops().front().arrives_ms == Sailors::moored_at);
    BOOST_TEST(play.ship().path.at(play.ms()).moored);
    BOOST_TEST(same(play.of_ship(), {.x = home_x, .y = home_y, .z = home_z - deck, .orientation = 3.1415927F}));
    Place const some{.x = 12, .y = -7, .z = 3, .orientation = 5};
    BOOST_TEST(same(world::put_on(play.of_ship(), world::carried(play.of_ship(), some)), some));
}

// Who comes into the world beside it has it in the update of its own creation, before itself; the time of its way is that of our clock.
BOOST_DATA_TEST_CASE(who_comes_sees_it_at_once, each_version, version)
{
    Sailors play{version};
    play.arrive(1);
    std::vector<std::uint64_t> before;
    BOOST_REQUIRE(play.created(1, 1, &before));
    BOOST_TEST(std::ranges::contains(before, play.guid()));
    auto const ship = play.created(1, play.guid()).value();
    BOOST_TEST(ship.type_id == 5);
    BOOST_TEST(ship.path_ms == play.ms());
    BOOST_TEST((ship.movement.x == 0 && ship.movement.y == 0 && ship.movement.z == 0));
    BOOST_TEST(std::abs(ship.movement.orientation) > 3.14F);
    auto const value = [&](Field field) { return ship.values.at(client::slot(field)->position); };
    BOOST_TEST(value(Field::OBJECT_FIELD_ENTRY) == swift);
    BOOST_TEST(value(Field::GAMEOBJECT_FLAGS) == 40U);
    BOOST_TEST(value(Field::GAMEOBJECT_LEVEL) == (version == Expansion::wotlk ? play.period() : 0U));
    BOOST_TEST(client::is_transport_guid(version, play.guid()));
    BOOST_TEST(!play.sees(1, play.ship(slow).guid)); // 700 yards away
}

// What the official servers wrote of one, 3.3.0a: the same bytes, but for the flag of a word that no client reads.
BOOST_AUTO_TEST_CASE(as_the_official_servers_told_it)
{
    Sailors play{Expansion::wotlk};
    client::PlacedObject placed;
    placed.guid = 0x1FC0000000000016;
    placed.orientation = -2.716151714324951F;
    placed.time_ms = 918831925;
    placed.progress = static_cast<std::uint16_t>(std::lround(static_cast<double>(placed.time_ms % 230162) * 0xFFFF / 230162));
    placed.rotation = {.x = 0, .y = 0, .z = 0, .w = 0};
    Bytes out;
    client::write_create_object_head<Expansion::wotlk>(out, placed, 15);
    client::write_values(out, client::object_values({.guid = placed.guid, .appears = false, .x = 0, .y = 0, .z = 0, .orientation = 0, .rotation = placed.rotation, .path_rotation = {}, .offer = 0, .time_ms = 0, .progress = placed.progress},
        {.entry = 176231, .display = 3015, .scale = 1, .flags = 40, .faction = 0, .level = 230162, .type = 15}).all());
    std::string hex;
    for (auto const byte : out)
        hex += std::format("{:02x}", byte);
    BOOST_TEST(hex == "02c116c01f0542020000000000000000000000006ed52dc0"
                      "3543c436" "0000000000000000" "011f630300" "160000000000c01f2100000067b002000000803fc70b0000280000000000803f00000d1c12830300010f00ff");
}

// Once a second those who stand still look for it too; it is gone in a word of its own when it leaves the map, and there again when it comes back.
BOOST_DATA_TEST_CASE(it_leaves_and_comes_back, each_version, version)
{
    Sailors play{version};
    play.arrive(1, home_x + 200);
    play.arrive(2, home_x, {}, 1);
    play.turn();
    BOOST_TEST(play.sees(1, play.guid()));
    BOOST_TEST(!play.sees(2, play.guid()));
    play.told.clear();
    play.until(play.leaves_the_map() - 200);
    BOOST_TEST(play.sees(1, play.guid()));
    BOOST_TEST(play.heard(1, Opcode::SMSG_DESTROY_OBJECT).empty());
    play.turn(4);
    BOOST_TEST(!play.sees(1, play.guid()));
    BOOST_TEST_REQUIRE(play.heard(1, Opcode::SMSG_DESTROY_OBJECT).size() == 1U);
    BOOST_TEST((play.heard(1, Opcode::SMSG_DESTROY_OBJECT)[0] == client::write_destroy_object(play.guid())));
    for (auto const& update : play.updates(1))
        BOOST_TEST(!std::ranges::contains(update.out_of_range, play.guid())); // not twice
    BOOST_TEST((play.map(1).find(play.guid()) == entt::null));
    // On the other map, 200 yards from where 2 stands... at its other end.
    play.told.clear();
    play.type(2, std::format(".go {} {} {}", there_x, there_y, deck));
    play.turn(12);
    BOOST_TEST(play.sees(2, play.guid()));
    play.told.clear();
    play.until(100);
    play.turn(12);
    BOOST_TEST(!play.sees(2, play.guid()));
    BOOST_TEST(play.sees(1, play.guid()));
    BOOST_TEST(play.created(1, play.guid()).has_value());
}

// 300 yards, and 25 more before it is lost. A rule, looked at by those who stand still too.
BOOST_DATA_TEST_CASE(how_far_one_sees_it, each_version, version)
{
    Sailors play{version};
    play.arrive(1, home_x - 290);
    play.arrive(2, home_x - 310);
    play.turn();
    BOOST_TEST(play.sees(1, play.guid()));
    BOOST_TEST(!play.sees(2, play.guid()));
    play.rule(rules::Rule::sight_transport, 500);
    play.turn(12);
    BOOST_TEST(play.sees(2, play.guid()));
    play.rule(rules::Rule::sight_transport, 200);
    play.turn(12);
    BOOST_TEST(!play.sees(1, play.guid()));
    BOOST_TEST_REQUIRE(!play.updates(1).empty());
    BOOST_TEST(std::ranges::contains(play.updates(1).back().out_of_range, play.guid()));
}

// Its client keeps it still until it is answered.
BOOST_DATA_TEST_CASE(what_it_is, each_version, version)
{
    Sailors play{version};
    play.arrive(1);
    play.say(1, Opcode::CMSG_GAMEOBJECT_QUERY, client::write_object_query({.entry = swift, .guid = play.guid()}));
    auto const answer = client::read_object_query_response(play.heard(1, Opcode::SMSG_GAMEOBJECT_QUERY_RESPONSE).at(0)).value();
    BOOST_TEST((answer.known && answer.type == 15 && answer.display == 3015 && answer.name == "Ship (The Swift)"));
    BOOST_TEST((answer.fields[0] == 90 && answer.fields[1] == 10 && answer.fields[2] == 10 && answer.fields[5] == 1));
    play.say(1, Opcode::CMSG_GAMEOBJECT_QUERY, client::write_object_query({.entry = 902, .guid = 0}));
    BOOST_TEST(!client::read_object_query_response(play.heard(1, Opcode::SMSG_GAMEOBJECT_QUERY_RESPONSE).at(1)).value().known);
}

// It stands still aboard, says nothing, and is carried; who looks on is told of its steps with its place on the ship.
BOOST_DATA_TEST_CASE(it_is_carried, each_version, version)
{
    Sailors play{version};
    play.arrive(1);
    play.arrive(2, home_x + 5);
    play.turn();
    play.told.clear();
    play.board(1, on_deck);
    BOOST_TEST(play.is_aboard(1));
    BOOST_TEST(same(play.place(1), world::carried(play.of_ship(), on_deck)));
    if (version != Expansion::classic)
        BOOST_TEST(play.names(2).empty()); // no client reads that one
    play.aboard(1, beside, f::forward, Opcode::MSG_MOVE_START_FORWARD);
    play.aboard(1, on_deck, 0, Opcode::MSG_MOVE_STOP);
    auto const moved = client::read_moved(play.heard(2, Opcode::MSG_MOVE_STOP).at(0)).value().movement;
    BOOST_TEST(moved.transport.guid == play.guid());
    BOOST_TEST((moved.transport.x == on_deck.x && moved.transport.y == on_deck.y && moved.transport.z == on_deck.z));
    BOOST_TEST(same({moved.x, moved.y, moved.z, moved.orientation}, world::carried(play.of_ship(), on_deck)));

    play.told.clear();
    auto const before = play.place(1);
    play.wait(25s); // it left the quay
    BOOST_TEST(same(play.place(1), world::carried(play.of_ship(), on_deck)));
    BOOST_TEST(play.place(1).x > before.x + 20);
    BOOST_TEST(play.heard(2, Opcode::MSG_MOVE_HEARTBEAT).empty());
    play.check_its_passengers(2, true);

    // One that comes meanwhile: the ship before its passenger, that has its place on both.
    play.arrive(3, play.place(1).x);
    play.turn();
    std::vector<std::uint64_t> earlier;
    auto const seen = play.created(3, 1, &earlier).value();
    BOOST_TEST(std::ranges::contains(earlier, play.guid()));
    BOOST_TEST((seen.motion.flags & f::on_transport) != 0U);
    BOOST_TEST(seen.motion.transport.guid == play.guid());
    BOOST_TEST((seen.motion.transport.x == on_deck.x && seen.motion.transport.orientation == on_deck.orientation));
    BOOST_TEST(world::within({seen.motion.x, seen.motion.y, seen.motion.z, 0}, play.place(1), 1.1F));
    play.check_its_passengers(3, false);
}

BOOST_DATA_TEST_CASE(it_steps_off, each_version, version)
{
    Sailors play{version};
    play.arrive(1);
    play.arrive(2, home_x + 5);
    play.turn();
    play.board(1, on_deck);
    play.turn(3);
    play.told.clear();
    play.step_off(1, home_x + 8);
    BOOST_TEST(!play.is_aboard(1));
    BOOST_TEST(play.place(1).x == home_x + 8);
    play.move(1, home_x + 9);
    auto const moved = client::read_moved(play.heard(2, Opcode::MSG_MOVE_HEARTBEAT).back()).value().movement;
    BOOST_TEST((moved.flags & f::on_transport) == 0U);
    play.wait(25s);
    BOOST_TEST(play.place(1).x == home_x + 9);
}

// What is no ship, one its client was not told of, a place too far from its middle: its movement does not count.
BOOST_DATA_TEST_CASE(it_is_not_believed, each_version, version)
{
    Sailors play{version};
    play.arrive(1);
    play.turn();
    auto const before = play.place(1);
    play.aboard(1, on_deck, 0, Opcode::MSG_MOVE_HEARTBEAT, play.ship(slow).guid);
    play.aboard(1, on_deck, 0, Opcode::MSG_MOVE_HEARTBEAT, 1);
    play.aboard(1, on_deck, 0, Opcode::MSG_MOVE_HEARTBEAT, 0x1FC0000000000777);
    play.aboard(1, {.x = 101, .y = 0, .z = 0, .orientation = 0});
    BOOST_TEST(!play.is_aboard(1));
    BOOST_TEST(same(play.place(1), before));
    // A place in the world that is not that of the ship is not looked at: that of its client, just come, is not known to it yet.
    client::MovementInfo info;
    info.flags = f::on_transport;
    info.time = play.ms();
    info.x = on_deck.x;
    info.y = on_deck.y;
    info.z = on_deck.z;
    info.transport = {.guid = play.guid(), .x = on_deck.x, .y = on_deck.y, .z = on_deck.z, .orientation = on_deck.orientation, .time = 0};
    play.say(1, Opcode::MSG_MOVE_HEARTBEAT, client::write_movement(info, 1));
    BOOST_TEST(same(play.place(1), world::carried(play.of_ship(), on_deck)));
}

// Who sees a passenger knows its ship, however near the rules let ships be seen: 2.4.3's client ends otherwise.
BOOST_DATA_TEST_CASE(the_ship_before_its_passengers, each_version, version)
{
    Sailors play{version};
    play.rule(rules::Rule::sight_distance, 300);
    play.rule(rules::Rule::sight_transport, 100);
    play.arrive(1);
    play.arrive(2, home_x + 200);
    play.turn(12);
    BOOST_TEST(play.sees(2, 1));
    BOOST_TEST(!play.sees(2, play.guid()));
    play.told.clear();
    play.board(1, on_deck);
    play.aboard(1, beside, 0, Opcode::MSG_MOVE_STOP);
    BOOST_TEST(play.heard(2, Opcode::MSG_MOVE_STOP).empty()); // nothing before the ship
    play.turn();
    BOOST_TEST(play.sees(2, play.guid()));
    std::vector<std::uint64_t> earlier;
    BOOST_TEST_REQUIRE(play.created(2, 1, &earlier).has_value());
    BOOST_TEST(std::ranges::contains(earlier, play.guid()));
    play.aboard(1, on_deck, 0, Opcode::MSG_MOVE_STOP);
    BOOST_TEST(play.heard(2, Opcode::MSG_MOVE_STOP).size() == 1U);
    play.turn(12); // and it keeps it
    BOOST_TEST(play.sees(2, play.guid()));
    play.check_its_passengers(2, false);
    play.step_off(1, home_x);
    play.turn(24);
    BOOST_TEST(!play.sees(2, play.guid()));
}

// Two cross together, a third one on the quay sees them go.
BOOST_DATA_TEST_CASE(two_cross_together, each_version, version)
{
    Sailors play{version};
    play.arrive(1);
    play.arrive(2, home_x + 5);
    play.arrive(3, home_x + 250);
    play.arrive(4, there_x, {}, 1);
    play.type(4, std::format(".go {} {} {}", there_x + 20, there_y - 180, deck));
    play.turn();
    play.board(1, on_deck);
    play.board(2, beside);
    play.until(play.leaves_the_map() - 1000);
    play.told.clear();
    BOOST_TEST((play.sees(1, 2) && play.sees(3, 1) && play.sees(3, play.guid())));
    play.turn(8);
    BOOST_TEST(play.heard(1, Opcode::SMSG_TRANSFER_PENDING).empty()); // not too early
    play.turn(2);
    for (Guid const who : {1U, 2U})
    {
        auto const& on = who == 1 ? on_deck : beside;
        BOOST_TEST_REQUIRE(play.heard(who, Opcode::SMSG_TRANSFER_PENDING).size() == 1U);
        auto const pending = client::read_transfer(play.heard(who, Opcode::SMSG_TRANSFER_PENDING)[0]).value();
        BOOST_TEST((pending.map == 1U && pending.by == client::ByShip{.ship = swift, .from = 0}));
        auto const to = client::read_new_world(play.heard(who, Opcode::SMSG_NEW_WORLD).at(0)).value();
        BOOST_TEST((to.map == 1U && to.x == on.x && to.y == on.y && to.z == on.z && to.orientation == on.orientation));
        BOOST_TEST(play.heard(who, Opcode::SMSG_FORCE_MOVE_ROOT).size() == 1U); // it moves no more
        BOOST_TEST(play.map_of(who) == 1U);
    }
    BOOST_TEST(play.names(1).find("SMSG_FORCE_MOVE_ROOT") < play.names(1).find("SMSG_TRANSFER_PENDING"));
    play.turn(3);
    BOOST_TEST((!play.sees(3, 1) && !play.sees(3, 2) && !play.sees(3, play.guid())));
    std::vector<std::uint64_t> gone;
    for (auto const& body : play.heard(3, Opcode::SMSG_DESTROY_OBJECT))
        gone.push_back(destroyed(body));
    BOOST_TEST(gone == (std::vector<std::uint64_t>{1, 2, play.guid()}), boost::test_tools::per_element()); // it leaves a moment after them
    play.check_its_passengers(3, true);
    BOOST_TEST(play.sees(4, play.guid()));

    play.told.clear();
    play.wait(2s);
    play.ready(1);
    std::vector<std::uint64_t> earlier;
    auto const itself = play.created(1, 1, &earlier).value();
    BOOST_TEST(std::ranges::contains(earlier, play.guid()));
    BOOST_TEST((itself.movement.transport.guid == 0 && itself.motion.transport.guid == play.guid() && itself.motion.transport.x == on_deck.x && itself.motion.transport.orientation == on_deck.orientation));
    BOOST_TEST(same(play.place(1), world::carried(play.of_ship(), on_deck)));
    BOOST_TEST(play.is_aboard(1));
    play.wait(3s);
    play.ready(2);
    play.turn(2);
    BOOST_TEST((play.sees(1, 2) && play.sees(2, 1) && play.sees(4, 1) && play.sees(4, 2)));
    BOOST_TEST((play.created(1, 2)->motion.transport.guid == play.guid() && play.created(2, 1)->motion.transport.guid == play.guid()));
    BOOST_TEST(same(play.place(2), world::carried(play.of_ship(), beside)));
    for (Guid const who : {1U, 2U, 4U})
        play.check_its_passengers(who, who == 4);
    // Its first word there, from a client that did not place the ship yet.
    play.board(1, on_deck);
    BOOST_TEST(same(play.place(1), world::carried(play.of_ship(), on_deck), 1.1F));
    play.aboard(1, beside, f::forward, Opcode::MSG_MOVE_START_FORWARD);
    BOOST_TEST(client::read_moved(play.heard(2, Opcode::MSG_MOVE_START_FORWARD).at(0)).value().movement.transport.guid == play.guid());

    // And back, all the way round.
    play.until(play.period() - 100);
    play.turn(3);
    BOOST_TEST((play.map_of(1) == 0U && play.map_of(2) == 0U));
    play.ready(1);
    play.ready(2);
    play.turn(12);
    BOOST_TEST((play.is_aboard(1) && play.sees(1, 2) && same(play.place(1), world::carried(play.of_ship(), beside))));
}

// Its client is there before the ship: it waits for it.
BOOST_DATA_TEST_CASE(faster_than_the_ship, each_version, version)
{
    Sailors play{version};
    play.arrive(1);
    play.turn();
    play.board(1, on_deck);
    play.until(play.leaves_the_map() - 500);
    play.told.clear();
    while (play.heard(1, Opcode::SMSG_NEW_WORLD).empty())
        play.turn();
    BOOST_TEST(play.ms() % play.period() < play.leaves_the_map());
    play.told.clear();
    play.ready(1);
    BOOST_TEST(!play.created(1, 1).has_value());
    play.turn(3);
    BOOST_TEST(play.created(1, 1).has_value());
    BOOST_TEST(play.is_aboard(1));
    BOOST_TEST(play.sees(1, play.guid()));
    BOOST_TEST(same(play.place(1), world::carried(play.of_ship(), on_deck)));
    play.check_its_passengers(1, false);
}

// So slow that the ship is gone again: back where it boarded.
BOOST_DATA_TEST_CASE(slower_than_the_ship, each_version, version)
{
    Sailors play{version};
    play.arrive(1, home_x + 2);
    play.turn();
    play.board(1, on_deck);
    play.until(play.leaves_the_map() - 100);
    play.turn(2);
    BOOST_TEST(play.map_of(1) == 1U);
    play.until(100); // it is on the map 0
    play.told.clear();
    play.ready(1);
    BOOST_TEST(!play.is_aboard(1));
    play.turn();
    BOOST_TEST(play.map_of(1) == 0U);
    auto const to = client::read_new_world(play.heard(1, Opcode::SMSG_NEW_WORLD).at(0)).value();
    BOOST_TEST((to.map == 0U && to.x == home_x + 2 && to.z == home_z));
    BOOST_TEST(!client::read_transfer(play.heard(1, Opcode::SMSG_TRANSFER_PENDING).at(0)).value().by.has_value());
    play.ready(1);
    play.turn();
    BOOST_TEST((!play.is_aboard(1) && play.place(1).x == home_x + 2));
    play.check_its_passengers(1, false);
}

// Kept where it boarded, whatever the map: else it would come back above the sea.
BOOST_DATA_TEST_CASE(where_it_is_kept, each_version, version)
{
    Sailors play{version};
    play.arrive(1, home_x + 2);
    play.turn();
    play.board(1, on_deck);
    play.wait(25s);
    auto const kept = [&] {
        auto const at = play.state(1).place;
        return at.map_id == 0 && at.zone_id == 12 && static_cast<float>(at.pos_x) == home_x + 2 && static_cast<float>(at.pos_z) == home_z;
    };
    BOOST_TEST(kept());
    play.until(play.leaves_the_map() - 100);
    play.turn(2);
    BOOST_TEST((play.map_of(1) == 1U && kept())); // on the road
    play.ready(1);
    play.turn(5);
    play.say(1, Opcode::CMSG_ZONEUPDATE, {15, 0, 0, 0});
    BOOST_TEST(kept());
    // Once it stepped off there, it is there.
    client::MovementInfo info;
    info.time = play.ms();
    info.x = there_x + 5;
    info.y = there_y;
    info.z = deck;
    play.say(1, Opcode::MSG_MOVE_HEARTBEAT, client::write_movement(info, 1));
    BOOST_TEST((play.state(1).place.map_id == 1 && play.state(1).place.zone_id == 15 && static_cast<float>(play.state(1).place.pos_x) == there_x + 5));
}

// It comes back with what was kept of it: aboard, wherever its ship is on that map; else where it boarded.
BOOST_DATA_TEST_CASE(it_comes_back, each_version, version)
{
    Sailors play{version};
    play.arrive(1, home_x + 2);
    play.arrive(2, home_x + 5);
    play.turn();
    auto const before = play.state(1).place;
    BOOST_TEST(!before.transport_guid.has_value());
    play.board(1, on_deck);
    play.wait(25s);
    auto const kept = play.state(1);
    BOOST_TEST_REQUIRE(kept.place.transport_guid.has_value());
    BOOST_TEST((*kept.place.transport_guid == play.guid() && kept.place.transport_x == on_deck.x && kept.place.transport_y == on_deck.y && kept.place.transport_z == on_deck.z && kept.place.transport_o == on_deck.orientation));
    auto const back = [&](Character who) {
        play.world->remove(1);
        play.told.clear();
        play.enter(std::move(who));
    };
    play.world->remove(1);
    play.wait(5s); // it sails on without it
    back(kept);
    BOOST_TEST(play.is_aboard(1));
    BOOST_TEST(same(play.place(1), world::carried(play.of_ship(), on_deck)));
    std::vector<std::uint64_t> earlier;
    BOOST_TEST(play.created(1, 1, &earlier)->motion.transport.guid == play.guid());
    BOOST_TEST(std::ranges::contains(earlier, play.guid()));
    auto const told = client::read_login_verify_world(play.heard(1, Opcode::SMSG_LOGIN_VERIFY_WORLD).at(0)).value();
    BOOST_TEST((told.map == 0U && told.x == play.place(1).x && told.z == play.place(1).z));
    play.turn(2);
    BOOST_TEST(play.sees(2, 1) == world::within(play.place(1), play.place(2), 100));
    play.check_its_passengers(1, false);
    // It is kept as it was, where it boarded too; it falls overboard, and is no more in the air than before.
    BOOST_TEST((play.state(1).place.transport_guid == play.guid() && static_cast<float>(play.state(1).place.pos_x) == home_x + 2 && static_cast<float>(play.state(1).place.pos_z) == home_z));
    play.move(1, play.place(1).x, f::falling);
    BOOST_TEST((!play.state(1).place.transport_guid && !play.state(1).place.transport_x && !play.state(1).place.transport_o));
    BOOST_TEST((static_cast<float>(play.state(1).place.pos_x) == home_x + 2 && static_cast<float>(play.state(1).place.pos_z) == home_z));

    auto const ashore = [&] { return !play.is_aboard(1) && play.map_of(1) == 0 && play.place(1).x == home_x + 2 && play.place(1).z == home_z && !play.state(1).place.transport_guid; };
    for (auto const wrong : {101.0, std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity()})
    {
        auto who = kept;
        who.place.transport_y = wrong;
        back(who);
        BOOST_TEST(ashore());
    }
    auto who = kept;
    who.place.transport_guid = play.guid() + 5;
    back(who);
    BOOST_TEST(ashore());
    // It is on the other map: it left after this one, between two turns.
    play.world->remove(1);
    play.until(play.leaves_the_map() - 100);
    play.now += 150ms;
    BOOST_TEST(play.ship().path.at(play.ms()).map == 1U);
    back(kept);
    BOOST_TEST(ashore());
    play.turn(3);
    BOOST_TEST(ashore());
    // And here again, before a turn.
    play.world->remove(1);
    play.until(play.period() - 100);
    play.now += 150ms;
    BOOST_TEST(play.ship().path.at(play.ms()).map == 0U);
    back(kept);
    BOOST_TEST(play.is_aboard(1));
    // It sails no more.
    play.world->remove(1);
    play.sail({});
    back(kept);
    BOOST_TEST(ashore());
}

// It left the world on the road, or beyond it, by its ship: aboard, and where it boarded.
BOOST_DATA_TEST_CASE(it_leaves_beyond_the_sea, each_version, version)
{
    Sailors play{version};
    play.arrive(1, home_x + 2);
    play.turn();
    play.board(1, on_deck);
    play.until(play.leaves_the_map() - 100);
    play.turn(2);
    for (int i = 0; i < 2; ++i) // on the road, then there
    {
        auto const at = play.state(1).place;
        BOOST_TEST((at.map_id == 0 && at.transport_guid == play.guid() && at.transport_x == on_deck.x));
        play.ready(1);
        play.turn(5);
    }
    auto const kept = play.state(1);
    play.world->remove(1);
    play.enter(kept);
    BOOST_TEST((!play.is_aboard(1) && play.map_of(1) == 0U && play.place(1).x == home_x + 2)); // its ship is on the map 1
}

// Being carried is no step; one of its own is.
BOOST_DATA_TEST_CASE(it_casts_while_it_is_carried, each_version, version)
{
    Sailors play{version};
    play.arrive(1, home_x, {id::lesser_heal});
    play.turn();
    play.board(1, on_deck);
    play.wait(25s); // under way
    auto const from = play.place(1);
    play.told.clear();
    play.cast(1, id::lesser_heal, 1);
    BOOST_TEST(play.refused(1) == -1);
    BOOST_TEST_REQUIRE(play.heard(1, Opcode::SMSG_SPELL_START).size() == 1U);
    play.wait(4s);
    BOOST_TEST(play.heard(1, Opcode::SMSG_SPELL_GO).size() == 1U);
    BOOST_TEST(!world::within(from, play.place(1), 30));

    play.told.clear();
    play.cast(1, id::lesser_heal, 1);
    play.turn(2);
    play.aboard(1, beside, f::forward, Opcode::MSG_MOVE_START_FORWARD);
    play.wait(4s);
    BOOST_TEST(play.heard(1, Opcode::SMSG_SPELL_START).size() == 1U);
    BOOST_TEST(play.heard(1, Opcode::SMSG_SPELL_GO).empty());
}

BOOST_DATA_TEST_CASE(no_duel_there, each_version, version)
{
    Sailors play{version};
    play.arrive(1, home_x, {id::duel});
    play.arrive(2, home_x + 5);
    play.turn();
    play.board(2, beside);
    play.cast(1, id::duel, 2);
    BOOST_TEST(play.refused(1) == play.number(spells::CastResult::no_dueling));
    BOOST_TEST(play.heard(2, Opcode::SMSG_DUEL_REQUESTED).empty());
    play.step_off(2, home_x + 5);
    play.turn(20);
    play.cast(1, id::duel, 2);
    play.turn();
    BOOST_TEST_REQUIRE(play.heard(2, Opcode::SMSG_DUEL_REQUESTED).size() == 1U);
    // It boards, and says yes.
    play.board(1, on_deck);
    play.say(2, Opcode::CMSG_DUEL_ACCEPTED, client::write_object_guid(play.field(2, Field::PLAYER_DUEL_ARBITER) | std::uint64_t{play.word(2, Field::PLAYER_DUEL_ARBITER, 1)} << 32U));
    BOOST_TEST(play.heard(2, Opcode::SMSG_DUEL_COUNTDOWN).empty());
    BOOST_TEST(play.heard(2, Opcode::SMSG_DUEL_COMPLETE).size() == 1U);
}

// It lies there and is carried, from map to map too; released, it lives again at its graveyard, and leaves no corpse above the sea.
BOOST_DATA_TEST_CASE(it_dies_aboard, each_version, version)
{
    Sailors play{version};
    play.arrive(1);
    play.turn();
    play.board(1, on_deck);
    play.type(1, ".die");
    play.wait(25s);
    BOOST_TEST((world::life_of(play.map(1), play.entity(1)) == world::Life::dead));
    BOOST_TEST(same(play.place(1), world::carried(play.of_ship(), on_deck)));
    play.told.clear();
    play.say(1, Opcode::CMSG_REPOP_REQUEST, version == Expansion::classic ? Bytes{} : Bytes{0});
    play.turn();
    BOOST_TEST((world::life_of(play.map(1), play.entity(1)) == world::Life::alive));
    BOOST_TEST(!play.is_aboard(1));
    BOOST_TEST(play.place(1).x == home_x + 200);
    BOOST_TEST(!play.state(1).rows.character_corpse.has_value());
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_HEALTH) == play.field(1, Field::UNIT_FIELD_MAXHEALTH) / 2);
}

BOOST_DATA_TEST_CASE(it_crosses_dead, each_version, version)
{
    Sailors play{version};
    play.arrive(1);
    play.turn();
    play.board(1, on_deck);
    play.type(1, ".die");
    play.until(play.leaves_the_map() - 100);
    play.turn(2);
    play.ready(1);
    play.turn(5);
    BOOST_TEST((play.map_of(1) == 1U && play.is_aboard(1) && world::life_of(play.map(1), play.entity(1)) == world::Life::dead));
}

// The way of who is led by the server is said on the ship, or its clients would take it off; it goes nowhere.
BOOST_DATA_TEST_CASE(it_is_afraid_aboard, each_version, version)
{
    Sailors play{version};
    play.arrive(1);
    play.turn();
    play.board(1, on_deck);
    play.wait(25s);
    play.told.clear();
    world::drive(play.map(1), play.entity(1), world::Drive::flees, 0);
    BOOST_TEST(play.heard(1, Opcode::SMSG_MONSTER_MOVE).empty());
    BOOST_TEST_REQUIRE(play.heard(1, Opcode::SMSG_MONSTER_MOVE_TRANSPORT).size() == 1U);
    auto const move = client::read_unit_move(play.heard(1, Opcode::SMSG_MONSTER_MOVE_TRANSPORT)[0], true).value();
    BOOST_TEST(move.transport == play.guid());
    BOOST_TEST((std::abs(move.from.x - on_deck.x) < 0.01F && std::abs(move.from.y - on_deck.y) < 0.01F && std::abs(move.from.z - on_deck.z) < 0.01F));
    play.wait(3s);
    BOOST_TEST(play.is_aboard(1));
    BOOST_TEST(same(play.place(1), world::carried(play.of_ship(), on_deck), 0.05F));
    world::drive(play.map(1), play.entity(1), world::Drive::none, 0);
    BOOST_TEST(play.heard(1, Opcode::SMSG_MONSTER_MOVE).empty());
    BOOST_TEST(play.is_aboard(1));
}

// Sent elsewhere by a spell, a command: it is aboard no more.
BOOST_DATA_TEST_CASE(it_is_sent_elsewhere, each_version, version)
{
    Sailors play{version};
    play.arrive(1);
    play.arrive(2, home_x + 5);
    play.turn();
    play.board(1, on_deck);
    play.board(2, beside);
    play.turn();
    play.told.clear();
    play.type(1, std::format(".go {} {} {}", home_x + 50, home_y, home_z));
    BOOST_TEST(!play.is_aboard(1));
    BOOST_TEST((client::read_moved(play.heard(2, Opcode::MSG_MOVE_TELEPORT).at(0)).value().movement.flags & f::on_transport) == 0U);
    play.type(2, std::format(".go {} {} {} 1", there_x, there_y, deck));
    play.turn();
    BOOST_TEST(!client::read_transfer(play.heard(2, Opcode::SMSG_TRANSFER_PENDING).at(0)).value().by.has_value());
    BOOST_TEST(client::read_new_world(play.heard(2, Opcode::SMSG_NEW_WORLD).at(0)).value().x == there_x);
    play.ready(2);
    play.turn();
    BOOST_TEST(!play.is_aboard(2));
}

// The rules say that it sails no more, or otherwise: those aboard are put back where they boarded. One that did not change keeps them.
BOOST_DATA_TEST_CASE(it_sails_no_more, each_version, version)
{
    Sailors play{version};
    play.arrive(1);
    play.turn();
    play.board(1, on_deck);
    play.wait(25s);
    gamedata::ShipKinds ships{{swift, play.ship().kind}};
    play.told.clear();
    play.sail(ships);
    play.turn(2);
    BOOST_TEST(play.is_aboard(1));
    BOOST_TEST(play.heard(1, Opcode::SMSG_DESTROY_OBJECT).empty());
    ships.at(swift).speed = 11;
    play.sail(ships);
    play.turn(2);
    BOOST_TEST(!play.is_aboard(1));
    BOOST_TEST(play.place(1).x == home_x);
    play.sail({});
    play.turn(2);
    BOOST_TEST((play.map(1).find(std::uint64_t{client::transport_guid_high(version, true)} << 48U | swift) == entt::null));
}

// It falls from where its ship is by now; who is carried up and down does not fall.
BOOST_DATA_TEST_CASE(it_falls_from_there, each_version, version)
{
    Sailors play{version};
    play.arrive(1);
    play.turn();
    auto const health = play.field(1, Field::UNIT_FIELD_HEALTH);
    play.board(1, on_deck);
    play.aboard(1, on_deck, f::falling, Opcode::MSG_MOVE_JUMP);
    play.aboard(1, on_deck, 0, Opcode::MSG_MOVE_FALL_LAND);
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_HEALTH) == health);
    play.aboard(1, on_deck, f::falling, Opcode::MSG_MOVE_JUMP);
    client::MovementInfo info;
    info.time = play.ms();
    info.x = home_x;
    info.y = home_y;
    info.z = play.place(1).z - 30;
    play.say(1, Opcode::MSG_MOVE_FALL_LAND, client::write_movement(info, 1));
    BOOST_TEST(play.field(1, Field::UNIT_FIELD_HEALTH) < health);
}

// It jumps, and its ship is much lower when it is on it again: that is no fall.
BOOST_DATA_TEST_CASE(it_is_carried_down, each_version, version)
{
    Sailors play{version};
    auto const zeppelin = [&] { return world::place_of(play.ship(slow).path.at(play.ms())); };
    while (!play.ship(slow).path.at(play.ms()).moored)
        play.turn();
    play.arrive(1, zeppelin().x);
    play.turn(2);
    auto const guid = play.ship(slow).guid;
    play.aboard(1, on_deck, 0, Opcode::MSG_MOVE_HEARTBEAT, guid);
    auto const before = play.place(1).z;
    while (play.place(1).z < before + 40)
        play.turn();
    play.aboard(1, on_deck, f::falling, Opcode::MSG_MOVE_JUMP, guid);
    while (play.place(1).z > before + 5) // its way begins again, from below
        play.turn();
    play.aboard(1, on_deck, 0, Opcode::MSG_MOVE_FALL_LAND, guid);
    BOOST_TEST(play.is_aboard(1));
    BOOST_TEST(play.heard(1, Opcode::SMSG_ENVIRONMENTALDAMAGELOG).empty());
}

// The time of its way is that of its client's clock when it reads it: half a round trip later. 1.12.1 is never asked for its clock.
BOOST_DATA_TEST_CASE(its_time_when_it_is_read, each_version, version)
{
    Sailors play{version};
    play.arrive(1);
    play.told.clear();
    while (play.heard(1, Opcode::SMSG_TIME_SYNC_REQ).empty() && play.ms() % play.period() < 15'000)
        play.turn();
    if (auto const asked = play.heard(1, Opcode::SMSG_TIME_SYNC_REQ); !asked.empty())
    {
        play.turn(2);
        play.say(1, Opcode::CMSG_TIME_SYNC_RESP, client::write_time_sync_response({.counter = asked.back().at(0), .client_ms = 5000}));
    }
    play.type(1, std::format(".go {} {} {}", home_x + 600, home_y, home_z));
    play.turn(2);
    BOOST_TEST(!play.sees(1, play.guid()));
    play.told.clear();
    play.type(1, std::format(".go {} {} {}", home_x, home_y, home_z));
    play.turn();
    BOOST_TEST(play.created(1, play.guid()).value().path_ms == play.ms() + (version == Expansion::classic ? 0 : 100));
}

// 3.3.5a says a place on a ship as such.
BOOST_AUTO_TEST_CASE(where_a_spell_is_aimed)
{
    Sailors play{Expansion::wotlk};
    play.arrive(1);
    client::SpellTargets targets;
    BOOST_TEST(!world::aimed_at(play.map(1), targets).has_value());
    targets.mask = client::target_flag::to_place;
    targets.to = {.transport = play.guid(), .x = on_deck.x, .y = on_deck.y, .z = on_deck.z};
    BOOST_TEST(world::within(world::aimed_at(play.map(1), targets).value(), world::carried(play.of_ship(), on_deck), 0.01F));
    targets.to.transport = 0x1FC0000000000777;
    BOOST_TEST(!world::aimed_at(play.map(1), targets).has_value());
}

// The clocks of the clients turn over every 49 days: ours is the same number.
BOOST_DATA_TEST_CASE(the_clock_turns_over, each_version, version)
{
    Sailors play{version};
    play.now += std::chrono::milliseconds{0x100000000LL - play.ms() - 2000};
    play.arrive(1);
    play.turn(12);
    for (int i = 0; i < 40; ++i)
    {
        play.turn();
        bool const here = play.ship().path.at(play.ms()).map == 0;
        BOOST_TEST((play.map(1).find(play.guid()) != entt::null) == here);
    }
}

// Put on its deck by a command, it never stood on the quay: when its ship is gone, it is on that quay all the same, not in the air.
BOOST_DATA_TEST_CASE(straight_on_its_deck, each_version, version)
{
    Sailors play{version};
    terrain::Tile tile;
    tile.heights.resize(terrain::chunk_count);
    for (auto& chunk : tile.heights)
        chunk.fill(home_z);
    terrain::TerrainFile file{version, 0};
    for (std::uint32_t row = 47; row <= 49; ++row)
        for (std::uint32_t column = 31; column <= 33; ++column)
            file.tile(row, column, encode(tile));
    terrain::Terrains all;
    all.add(0, terrain::Terrain::parse(file.bytes(), version, 0).value());
    play.shared_tables->set_terrain(version, std::move(all));
    constexpr float in_the_air = home_z + 30;
    world::Place const high{.x = 0, .y = 0, .z = deck + 30, .orientation = 0};
    for (Guid const guid : {Guid{1}, Guid{2}})
    {
        play.arrive(guid, home_x + 2);
        play.turn();
        if (guid == 1) // the other one walks aboard
        {
            play.told.clear();
            play.type(guid, std::format(".go {} {} {}", home_x + 2, home_y, in_the_air));
            play.turn();
            for (auto const& body : play.heard(guid, Opcode::MSG_MOVE_TELEPORT_ACK))
                play.say(guid, Opcode::MSG_MOVE_TELEPORT_ACK, client::write_teleport_ack(client::read_teleport(body).value().order, 5000));
            play.turn();
            BOOST_TEST_REQUIRE(play.place(guid).z == in_the_air);
        }
        play.board(guid, high);
        BOOST_TEST_REQUIRE(play.is_aboard(guid));
    }
    auto const kept = [&](Guid guid) { return play.state(guid).place; };
    BOOST_TEST(kept(1).pos_z < home_z + 1);
    BOOST_TEST(std::hypot(kept(1).pos_x - home_x, kept(1).pos_y - home_y) >= 15);
    BOOST_TEST(std::hypot(kept(1).pos_x - home_x, kept(1).pos_y - home_y) <= 91);
    BOOST_TEST(static_cast<float>(kept(2).pos_x) == home_x + 2);
    // When its ship sails no more, there it is.
    play.sail({});
    play.turn(2);
    BOOST_TEST(!play.is_aboard(1));
    BOOST_TEST(play.place(1).z < home_z + 1);
}

// The terrain of another map alone, or none in its files: where it says that it stood is believed.
BOOST_DATA_TEST_CASE(without_the_terrain_of_its_map, each_version, version)
{
    Sailors play{version};
    play.shared_tables->set_terrain(version, terrain::Terrains{});
    play.arrive(1, home_x + 2);
    play.turn();
    play.board(1, on_deck);
    BOOST_TEST_REQUIRE(play.is_aboard(1));
    auto const at = play.state(1).place;
    BOOST_TEST(static_cast<float>(at.pos_x) == home_x + 2);
    BOOST_TEST(static_cast<float>(at.pos_z) == home_z);
}

BOOST_DATA_TEST_CASE(what_its_command_says, each_version, version)
{
    Sailors play{version};
    play.arrive(1);
    play.type(1, ".ship");
    auto const lines = play.lines(1);
    BOOST_TEST_REQUIRE(lines.size() == 2U);
    BOOST_TEST(lines[0] == "900 Ship (The Swift): at Menethil, leaves in 0:19");
    play.wait(20s);
    play.told.clear();
    play.type(1, ".ship swift");
    BOOST_TEST_REQUIRE(play.lines(1).size() == 2U); // without the terrain it goes nowhere
    BOOST_TEST(play.lines(1)[0].starts_with("900 Ship (The Swift): at Theramore in 0:"));
}

// On the ways of the clients: to each quay on foot, from there to its ship, and all the way round. What they cost.
BOOST_DATA_TEST_CASE(on_the_ways_of_the_clients, each_version, version)
{
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    if (where == nullptr || !extract::find_part(paths::from_utf8(where), version, extract::parts::database))
    {
        BOOST_TEST_MESSAGE("CM_REAL_CLIENT_DATA is not set: passed over");
        return;
    }
    static std::shared_ptr<Tables const> const all = Tables::read(paths::from_utf8(where)); // slow
    Play play{version};
    play.shared_tables = std::const_pointer_cast<Tables>(all);
    play.open();
    play.enter(1, priest);
    auto const& ships = world::fleet_of(world::shared_of(*play.world)).ships;
    BOOST_TEST(ships.size() == (version == Expansion::classic ? 9U : version == Expansion::tbc ? 10U : 20U));
    bool const has_terrain = all->terrain(version) != nullptr;
    auto const here = [&] { return play.map(1).place(play.entity(1)); };
    auto const go = [&](std::string const& line) {
        play.told.clear();
        play.type(1, line);
        play.turn();
        for (auto const& body : play.heard(1, Opcode::MSG_MOVE_TELEPORT_ACK))
            play.say(1, Opcode::MSG_MOVE_TELEPORT_ACK, client::write_teleport_ack(client::read_teleport(body).value().order, 5000));
        play.say(1, Opcode::MSG_MOVE_WORLDPORT_ACK);
        play.turn();
    };
    for (auto const& ship : ships)
    {
        auto const stops = ship->path.stops();
        std::string said;
        if (!stops.empty())
        {
            auto const clock = world::MapCopy::ms_at(play.now) % ship->path.period_ms();
            if (has_terrain)
            {
                go(std::format(".ship {}", ship->entry));
                said = play.lines(1).empty() ? "" : play.lines(1)[0];
                auto const next = std::ranges::find_if(stops, [&](auto const& one) { return clock < one.leaves_ms; });
                auto const moored = world::place_of(ship->path.at((next == stops.end() ? stops.front() : *next).arrives_ms));
                BOOST_TEST_MESSAGE(said << std::format("; the quay {:.0f} yards from its middle, {:.0f} higher", std::hypot(here().x - moored.x, here().y - moored.y), here().z - moored.z));
                BOOST_TEST((world::within(here(), moored, 100) || play.lines(1).back() == "It has no quay there."), said);
            }
        }
        // Aboard: where it is now, then all the way round.
        auto const at = ship->path.at(world::MapCopy::ms_at(play.now));
        if (all->places(version).map(at.map).kind != gamedata::Places::Kind::world)
            continue;
        go(std::format(".go {} {} {} {}", at.at.x, at.at.y, at.at.z + 10, at.map));
        auto const board = [&] {
            client::MovementInfo info;
            info.flags = client::move_flag::on_transport;
            info.time = world::MapCopy::ms_at(play.now);
            info.transport = {.guid = ship->guid, .x = 1, .y = 2, .z = 7, .orientation = 1, .time = info.time};
            play.say(1, Opcode::MSG_MOVE_HEARTBEAT, client::write_movement(info, 1));
        };
        board();
        BOOST_TEST_REQUIRE(world::is_aboard(play.map(1), play.entity(1)), ship->kind.name);
        if (has_terrain && all->terrain(version)->map(at.map) != nullptr)
        {
            auto const& ashore = play.map(1).registry().get<world::Aboard>(play.entity(1)).ashore.place;
            auto const floor = all->terrain(version)->at(at.map, ashore.x, ashore.y, ashore.z + 2);
            BOOST_TEST((std::abs(floor.height - ashore.z) < 2 && (!floor.water || floor.water->level < ashore.z)), ship->kind.name << " leaves nobody ashore");
        }
        std::set<std::uint32_t> maps;
        int crossed = 0;
        std::uint32_t const longest = 20 * 60 * 10; // turns: the slowest take twenty minutes and more
        for (std::uint32_t turns = 0; turns < std::min(ship->path.period_ms() / 100 + 20, longest); ++turns)
        {
            play.told.clear();
            play.turn();
            if (!play.heard(1, Opcode::SMSG_NEW_WORLD).empty())
            {
                ++crossed;
                play.turn(static_cast<int>(turns % 40)); // its client takes some time
                turns += turns % 40;
                play.say(1, Opcode::MSG_MOVE_WORLDPORT_ACK);
                play.turn(2);
            }
            maps.insert(play.map(1).key().map);
            auto const its = world::place_of(ship->path.at(world::MapCopy::ms_at(play.now)));
            if (!world::is_aboard(play.map(1), play.entity(1)) || !world::within(here(), world::carried(its, {.x = 1, .y = 2, .z = 7, .orientation = 1}), 0.01F))
            {
                BOOST_ERROR(ship->kind.name << ": lost on its way, on the map " << play.map(1).key().map);
                break;
            }
        }
        std::set<std::uint32_t> of_the_way;
        for (std::size_t i = 0; i < ship->path.legs(); ++i)
            of_the_way.insert(ship->path.leg(i).map);
        BOOST_TEST(maps == of_the_way, ship->kind.name);
        BOOST_TEST(crossed == (of_the_way.size() == 1 ? 0 : 2), ship->kind.name);
    }
    // With the player ashore, then aboard: what a turn takes.
    auto const cost = [&](std::string_view what) {
        constexpr int turns = 20'000;
        auto const begins = std::chrono::steady_clock::now();
        play.turn(turns);
        BOOST_TEST_MESSAGE(std::format("{}: {:.2f} us a turn, {} ships", what, std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - begins).count() / turns, ships.size()));
        play.told.clear();
    };
    go(".go -8949 -132 84 0");
    cost("one player, the ships sail");
    auto none = std::make_shared<rules::Game>(rules::original_game(version));
    none->ships.clear();
    play.world->set_game(std::move(none));
    cost("one player, no ship");
}

BOOST_AUTO_TEST_SUITE_END()
