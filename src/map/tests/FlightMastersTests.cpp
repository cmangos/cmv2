// SPDX-License-Identifier: MIT
// The map of the taxis: which nodes are known, what the clients ask, what they are answered, `.taxi`.
#include "map/tests/FlightsPlay.h"

#include "extract/manifest/Manifest.h"
#include "gamedata/Characters.h"
#include "gamedata/ClientData.h"

#include <cm/paths/Paths.h>

#include <cstdlib>
#include <set>

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;
using client::TaxiReply;

namespace cm::map::test
{

class Asking : public Flying
{
public:
    using Flying::Flying;
    [[nodiscard]] std::set<std::int32_t> known(Guid guid)
    {
        std::set<std::int32_t> out;
        for (auto const& row : state(guid).rows.character_taxi_node)
            out.insert(row.node_id);
        return out;
    }
    void fly(Guid guid, std::uint64_t master, std::vector<std::uint32_t> nodes)
    {
        told.clear();
        client::TaxiRequest request{.master = master, .said_price = {}, .nodes = std::move(nodes)};
        if (version != Expansion::wotlk && request.nodes.size() != 2)
            request.said_price = 1; // never believed
        if (request.nodes.size() == 2)
            say(guid, Opcode::CMSG_ACTIVATETAXI, client::write_activate_taxi(request));
        else
            say(guid, Opcode::CMSG_ACTIVATETAXIEXPRESS, client::write_activate_taxi_express(request));
    }
    [[nodiscard]] int reply(Guid guid) const
    {
        auto const all = heard(guid, Opcode::SMSG_ACTIVATETAXIREPLY);
        return all.size() != 1 ? -1 : static_cast<int>(client::read_taxi_reply(all.front()).value());
    }
};

} // namespace cm::map::test

namespace
{

int number_of(TaxiReply reply)
{
    return static_cast<int>(reply);
}

using Nodes = std::set<std::int32_t>;

} // namespace

BOOST_AUTO_TEST_SUITE(flight_masters)

BOOST_DATA_TEST_CASE(the_map_and_the_flight, each_version, version)
{
    Asking play{version};
    play.arrive(1);
    play.arrive(2, home_x + 3);
    play.turn();
    play.told.clear();
    // One node alone: the client would say that there is no path.
    play.type(1, ".taxi");
    BOOST_TEST(play.lines(1).back() == "You know this node alone: .taxi learn all.");
    BOOST_TEST(play.heard(1, Opcode::SMSG_SHOWTAXINODES).empty());
    play.type(1, ".taxi learn all");
    BOOST_TEST(play.lines(1).back() == "4 new nodes."); // those of its side
    BOOST_TEST(play.known(1) == (Nodes{2, 4, 5, 12, 28}), boost::test_tools::per_element());
    play.type(1, ".taxi");
    auto const map = client::read_taxi_map(play.heard(1, Opcode::SMSG_SHOWTAXINODES).at(0)).value();
    BOOST_TEST(map.master == 1U);
    BOOST_TEST(map.node == stormwind);
    BOOST_TEST(map.known.count() == 5U);
    BOOST_TEST((map.known.has(westfall) && !map.known.has(of_the_horde)));
    // Another one may not use it, nor may one name a master that is not there.
    play.type(2, ".taxi learn 4");
    play.fly(2, 1, {stormwind, westfall});
    BOOST_TEST(play.reply(2) == number_of(TaxiReply::no_master));
    play.fly(1, 0xF130000000000001ULL, {stormwind, westfall});
    BOOST_TEST(play.reply(1) == number_of(TaxiReply::no_master));
    // Each refusal is said, and leaves the map open.
    play.fly(1, 1, {westfall, darkshire});
    BOOST_TEST(play.reply(1) == number_of(TaxiReply::too_far));
    play.fly(1, 1, {stormwind, stormwind});
    BOOST_TEST(play.reply(1) == number_of(TaxiReply::same_node));
    play.fly(1, 1, {stormwind, darkshire});
    BOOST_TEST(play.reply(1) == number_of(TaxiReply::no_path));
    play.fly(1, 1, {stormwind, of_the_horde, darkshire});
    BOOST_TEST(play.reply(1) == number_of(TaxiReply::not_visited));
    play.map(1).registry().get<Character>(play.entity(1)).progress.money = 700;
    play.fly(1, 1, {stormwind, westfall, darkshire});
    BOOST_TEST(play.reply(1) == number_of(TaxiReply::not_enough_money));
    BOOST_TEST(!play.flies(1));
    play.map(1).registry().get<Character>(play.entity(1)).progress.money = 1000;
    auto const x = home_x + 40;
    play.move(1, x);
    play.fly(1, 1, {stormwind, westfall});
    BOOST_TEST(play.reply(1) == number_of(TaxiReply::too_far)); // it walked away
    play.move(1, home_x);
    play.told.clear();
    play.say(1, Opcode::CMSG_ACTIVATETAXI, {1, 2, 3});
    BOOST_TEST(play.reply(1) == number_of(TaxiReply::failed));
    play.fly(1, 1, {stormwind, westfall, darkshire});
    BOOST_TEST(play.reply(1) == number_of(TaxiReply::leaves));
    BOOST_TEST(play.flies(1));
    BOOST_TEST(play.money(1) == 890);
}

// What a client asks by itself of a master that it sees; and of one that is not there, no answer.
BOOST_DATA_TEST_CASE(what_is_asked_of_a_master, each_version, version)
{
    Asking play{version};
    play.arrive(1);
    play.turn();
    play.type(1, ".taxi learn 4");
    play.type(1, ".taxi");
    play.told.clear();
    play.say(1, Opcode::CMSG_TAXINODE_STATUS_QUERY, client::write_object_guid(1));
    BOOST_TEST(client::read_taxi_status(play.heard(1, Opcode::SMSG_TAXINODE_STATUS).at(0)).value().known);
    play.say(1, Opcode::CMSG_TAXIQUERYAVAILABLENODES, client::write_object_guid(1));
    BOOST_TEST(play.heard(1, Opcode::SMSG_SHOWTAXINODES).size() == 1U);
    if (version == Expansion::wotlk)
    {
        play.say(1, Opcode::CMSG_ENABLETAXI, client::write_object_guid(1));
        BOOST_TEST(play.heard(1, Opcode::SMSG_SHOWTAXINODES).size() == 2U);
    }
    // Its node unknown: learned, and no map.
    play.map(1).registry().get<Character>(play.entity(1)).rows.character_taxi_node.clear();
    play.told.clear();
    play.say(1, Opcode::CMSG_TAXINODE_STATUS_QUERY, client::write_object_guid(1));
    BOOST_TEST(!client::read_taxi_status(play.heard(1, Opcode::SMSG_TAXINODE_STATUS).at(0)).value().known);
    play.told.clear();
    play.say(1, Opcode::CMSG_TAXIQUERYAVAILABLENODES, client::write_object_guid(1));
    BOOST_TEST(play.names(1) == "SMSG_NEW_TAXI_PATH SMSG_TAXINODE_STATUS");
    BOOST_TEST(play.known(1) == Nodes{2}, boost::test_tools::per_element());
    play.told.clear();
    for (auto const opcode : {Opcode::CMSG_TAXINODE_STATUS_QUERY, Opcode::CMSG_TAXIQUERYAVAILABLENODES})
    {
        play.say(1, opcode, client::write_object_guid(77));
        play.say(1, opcode, {1});
    }
    BOOST_TEST(play.names(1).empty());
}

BOOST_DATA_TEST_CASE(the_command, each_version, version)
{
    Asking play{version};
    play.arrive(1);
    play.turn();
    auto const said = [&](std::string const& line) {
        play.told.clear();
        play.type(1, line);
        return play.lines(1);
    };
    using Lines = std::vector<std::string>;
    BOOST_TEST(said(".taxi storm") == (Lines{"Which one?", "Stormwind, Elwynn (2)", "Stormreach, Highlands (5)"}), boost::test_tools::per_element());
    BOOST_TEST(said(".taxi raven hill") == Lines{"No flight master has this name."}, boost::test_tools::per_element()); // a graveyard
    BOOST_TEST(said(".taxi nowhere") == Lines{"No flight master has this name."}, boost::test_tools::per_element());
    BOOST_TEST(said(".taxi 99") == Lines{"No node of the taxis has this number."}, boost::test_tools::per_element());
    BOOST_TEST(said(".taxi stormwind") == Lines{"You are there already."}, boost::test_tools::per_element());
    BOOST_TEST(said(".taxi stormreach") == Lines{"No flight goes there from here."}, boost::test_tools::per_element());
    BOOST_TEST(said(".taxi 23") == Lines{"No flight goes there from here."}, boost::test_tools::per_element()); // the Horde's
    BOOST_TEST(said(".taxi learn") == Lines{".taxi learn all, or the name or the number of a node"}, boost::test_tools::per_element());
    BOOST_TEST(said(".taxi learn westfall") == Lines{"You know this node now."}, boost::test_tools::per_element());
    BOOST_TEST(said(".taxi learn 4") == Lines{"You knew this node already."}, boost::test_tools::per_element());
    BOOST_TEST(!play.flies(1));
    // From far away: put at the nearest node first. Its beginning is enough for the name of the command.
    play.type(1, std::format(".go {} {} {}", home_x + 650, home_y + 50, home_z));
    (void)said(".tax 2");
    BOOST_TEST(play.flies(1));
    BOOST_TEST(play.names(1).contains("MSG_MOVE_TELEPORT_ACK SMSG_CLIENT_CONTROL_UPDATE"), play.names(1));
    BOOST_TEST(play.ways(1).at(0).from.x == home_x + 600);
    play.wait(60s);
    BOOST_TEST(play.gone(1) == 0);
    // Too far to talk to anyone.
    play.type(1, std::format(".go {} {} {}", home_x + 300, home_y, home_z));
    BOOST_TEST(said(".taxi").at(0).starts_with("No flight master of your side"));
    // Where nobody flies.
    play.type(1, ".go 5000 0 0 1");
    play.turn();
    play.say(1, Opcode::MSG_MOVE_WORLDPORT_ACK);
    BOOST_TEST(said(".taxi stormwind") == Lines{"No flight goes there from here."}, boost::test_tools::per_element());
    play.shared_tables->set_flights(version, {});
    BOOST_TEST(said(".taxi stormwind") == Lines{"The flights are in the client's data, which are not here: cm extract."}, boost::test_tools::per_element());
    play.demote(1);
    BOOST_TEST(said(".taxi stormwind") == Lines{".taxi stormwind"}, boost::test_tools::per_element());
}

BOOST_DATA_TEST_CASE(what_is_known_from_the_start, each_version, version)
{
    Asking play{version};
    play.arrive(1);
    BOOST_TEST(play.known(1) == Nodes{2}, boost::test_tools::per_element());
    // Given once.
    auto who = play.state(1);
    who.rows.character_taxi_node = {{.node_id = 4}};
    play.world->remove(1);
    play.enter(std::move(who));
    BOOST_TEST(play.known(1) == Nodes{4}, boost::test_tools::per_element());

    std::vector<gamedata::FlightNode> nodes;
    for (std::uint32_t node = 1; node <= 340; ++node)
        nodes.push_back({.id = node, .map = node < 99 ? node % 2 : 530U, .at = {}, .horde_mount = node == 40 ? 2224U : 0U, .alliance_mount = node == 41 ? 541U : 0U});
    play.shared_tables->set_flights(version, gamedata::Flights{nodes, {}});
    auto const of = [&](std::uint8_t race, std::uint8_t its_class) {
        auto one = Flying::character(9, its_class);
        one.identity.race = race;
        play.enter(std::move(one));
        auto const out = play.known(9);
        play.world->remove(9);
        return out;
    };
    bool const old = version == Expansion::classic;
    BOOST_TEST(of(4, priest) == (old ? Nodes{26, 27} : Nodes{26, 27, 100, 129}), boost::test_tools::per_element());
    BOOST_TEST(of(8, priest) == (old ? Nodes{23} : Nodes{23, 99, 130}), boost::test_tools::per_element());
    if (!old)
        BOOST_TEST(of(10, priest) == (Nodes{82, 99, 130}), boost::test_tools::per_element());
    if (version == Expansion::wotlk)
        BOOST_TEST(of(11, 6) == (Nodes{41, 94, 100, 129}), boost::test_tools::per_element());
    play.shared_tables->set_flights(version, {});
    BOOST_TEST(of(4, priest).empty()); // later, once the client's data are there
}

// As the client of 1.12.1 says it, race by race; and they are there in the others.
BOOST_DATA_TEST_CASE(in_the_data_of_the_clients, each_version, version)
{
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    if (where == nullptr || !extract::find_part(paths::from_utf8(where), version, extract::parts::database))
    {
        BOOST_TEST_MESSAGE("CM_REAL_CLIENT_DATA is not set: passed over");
        return;
    }
    auto client = gamedata::ClientData::open(paths::from_utf8(where), version).value();
    auto const races = client.template read<gamedata::ChrRace>().value();
    Asking play{version};
    play.shared_tables->set_flights(version, gamedata::Flights::read(client).value());
    for (auto const& race : races.rows())
    {
        if ((race.flags & gamedata::ChrRace::not_a_players) != 0 || race.id > 11 || race.id == 9)
            continue;
        auto one = Flying::character(9, priest);
        one.identity.race = static_cast<std::uint8_t>(race.id);
        play.enter(std::move(one));
        auto const known = play.known(9);
        play.world->remove(9);
        if (version != Expansion::classic)
        {
            BOOST_TEST(known.size() == (race.id == 4 ? 4U : 3U), race.name);
            continue;
        }
        Nodes said;
        for (std::int32_t node = 1; node <= 32; ++node)
            if ((race.starting_taxi_nodes >> (node - 1) & 1U) != 0)
                said.insert(node);
        BOOST_TEST_CONTEXT(race.name)
            BOOST_TEST(known == said, boost::test_tools::per_element());
    }
}

BOOST_AUTO_TEST_SUITE_END()
