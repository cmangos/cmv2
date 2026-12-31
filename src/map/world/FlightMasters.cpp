// SPDX-License-Identifier: MIT
#include "map/world/FlightMasters.h"

#include "game/client/packets/Taxi.h"
#include "gamedata/Flights.h"
#include "map/world/Chat.h"
#include "map/world/Flights.h"
#include "map/world/Shared.h"
#include "map/world/Subjects.h"
#include "map/world/Travel.h"

#include <algorithm>
#include <array>
#include <format>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cm::map::world
{

using client::Opcode;
using client::TaxiReply;
using gamedata::FlightNode;
using link::Expansion;

namespace
{

struct StandsForAMaster // whose map a command opened
{
    std::uint32_t node = 0;
};

gamedata::Flights const& flights_of(MapCopy const& m)
{
    return m.shared().tables->flights(m.shared().version);
}

link::Faction side_of(MapCopy const& m, entt::entity who)
{
    return m.registry().get<Player>(who).side;
}

movement::Point point(Place const& place) noexcept
{
    return {.x = place.x, .y = place.y, .z = place.z};
}

// --- What a character knows ---

struct OfRace
{
    std::uint8_t race = 0;
    std::uint32_t node = 0;
};
// The clients say it themselves in 1.12.1 (StartingTaxiNodes); the same since, for the races that were there.
constexpr std::array of_races{OfRace{1, 2}, OfRace{2, 23}, OfRace{3, 6}, OfRace{4, 26}, OfRace{4, 27}, OfRace{5, 11}, OfRace{6, 22}, OfRace{7, 6}, OfRace{8, 23}, OfRace{10, 82}, OfRace{11, 94}};

std::vector<std::uint32_t> known_from_the_start(MapCopy const& m, entt::entity who)
{
    constexpr std::uint8_t death_knight = 6;
    auto const& identity = m.registry().get<Character>(who).identity;
    auto const side = side_of(m, who);
    std::vector<std::uint32_t> out;
    for (auto const& one : of_races)
        if (one.race == identity.race)
            out.push_back(one.node);
    if (m.shared().version >= Expansion::tbc) // Honor Hold, Thrallmar, and by the Dark Portal
        for (auto const node : side == link::Faction::alliance ? std::array{100U, 129U} : std::array{99U, 130U})
            out.push_back(node);
    if (identity.class_id == death_knight)
        for (auto const& [id, node] : flights_of(m).nodes())
            if (node.map < 2 && gamedata::Flights::serves(node, side))
                out.push_back(id);
    std::erase_if(out, [&](std::uint32_t node) { return flights_of(m).node(node) == nullptr; });
    return out;
}

void enter(MapCopy& m, entt::entity who)
{
    if (!flights_of(m).nodes().empty() && m.registry().get<Character>(who).rows.character_taxi_node.empty())
        for (auto const node : known_from_the_start(m, who))
            learn_node(m, who, node);
}

void save(MapCopy const& m, entt::entity /*who*/, Character& rows)
{
    if (!m.shared().rules.flights_kept)
        rows.rows.character_taxi_node.clear();
}

client::TaxiNodes all_known(MapCopy const& m, entt::entity who)
{
    client::TaxiNodes out;
    for (auto const& row : m.registry().get<Character>(who).rows.character_taxi_node)
        out.add(static_cast<std::uint32_t>(row.node_id));
    return out;
}

// --- What is asked of a master ---

// The node of this master, that this player may talk to; 0: it is not there. To be completed when there are creatures.
std::uint32_t node_of(MapCopy const& m, entt::entity who, std::uint64_t master)
{
    auto const* const stands = m.registry().try_get<StandsForAMaster>(who);
    return stands != nullptr && master == m.ref(who).guid ? stands->node : 0;
}

void on_status(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const master = client::read_taxi_master(packet.body);
    if (auto const node = master ? node_of(m, who, *master) : 0; node != 0)
        m.send(who, Opcode::SMSG_TAXINODE_STATUS, client::write_taxi_status({.master = *master, .known = knows_node(m, who, node)}));
}

void talk(MapCopy& m, entt::entity who, std::uint64_t master, std::uint32_t node)
{
    if (is_flying(m, who))
        return;
    if (learn_node(m, who, node))
    {
        m.send(who, Opcode::SMSG_NEW_TAXI_PATH, {});
        m.send(who, Opcode::SMSG_TAXINODE_STATUS, client::write_taxi_status({.master = master, .known = true}));
        return;
    }
    m.send(who, Opcode::SMSG_SHOWTAXINODES, client::write_taxi_map({.master = master, .node = node, .known = all_known(m, who)}));
}

void on_map(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const master = client::read_taxi_master(packet.body);
    if (auto const node = master ? node_of(m, who, *master) : 0; node != 0)
        talk(m, who, *master, node);
}

TaxiReply answer(MapCopy& m, entt::entity who, client::TaxiRequest const& asked)
{
    auto const node = node_of(m, who, asked.master);
    if (node == 0)
        return TaxiReply::no_master;
    if (asked.nodes.front() != node)
        return TaxiReply::too_far;
    return take_off(m, who, {.nodes = asked.nodes});
}

// An answer always: without one, the map stays open and nothing says why.
template <auto read>
void on_activate(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const asked = read(packet.body);
    auto const reply = asked ? answer(m, who, *asked) : TaxiReply::failed;
    if (reply != TaxiReply::leaves)
        m.send(who, Opcode::SMSG_ACTIVATETAXIREPLY, client::write_taxi_reply(reply));
    else
        m.registry().remove<StandsForAMaster>(who);
}

// --- .taxi ---

std::string_view words_of(TaxiReply reply) noexcept
{
    switch (reply)
    {
    case TaxiReply::busy: return "Not now: you fight, cast, fly already, are held, dead or leaving.";
    case TaxiReply::mounted: return "You are on a mount already.";
    case TaxiReply::shapeshifted: return "Not in this form.";
    case TaxiReply::not_enough_money: return "You cannot pay for this flight: .addmoney.";
    case TaxiReply::same_node: return "You are there already.";
    case TaxiReply::too_far: return "The node is too far from here.";
    default: return "No flight goes there from here.";
    }
}

// The node a text stands for: its number, or its name. Null: it was said why.
FlightNode const* node_named(MapCopy const& m, entt::entity who, std::string_view text)
{
    constexpr std::size_t most_told = 12;
    constexpr double same_place = 200; // the masters of the two sides, in a place that has both under one name
    auto const& flights = flights_of(m);
    Arguments words{text};
    if (auto const number = words.number<std::uint32_t>(); number && words.rest().empty())
    {
        auto const* const out = flights.node(*number);
        if (out == nullptr)
            system_line(m, who, "No node of the taxis has this number.");
        return out;
    }
    auto found = m.shared().tables->places(m.shared().version).find(text);
    std::erase_if(found, [](auto const* one) { return !one->flight_master; });
    if (found.empty())
    {
        system_line(m, who, "No flight master has this name.");
        return nullptr;
    }
    std::vector<std::pair<FlightNode const*, std::string_view>> of_its_side;
    for (auto const* const one : found)
        if (auto const* const node = flights.nearest(one->map, {one->x, one->y, one->z}, side_of(m, who), same_place))
            if (std::ranges::none_of(of_its_side, [&](auto const& other) { return other.first == node; }))
                of_its_side.emplace_back(node, one->name);
    if (of_its_side.empty())
        system_line(m, who, "No flight master there serves your side.");
    if (of_its_side.size() == 1)
        return of_its_side.front().first;
    if (of_its_side.size() > 1)
        system_line(m, who, "Which one?");
    for (std::size_t i = 0; i < std::min(of_its_side.size(), most_told); ++i)
        system_line(m, who, std::format("{} ({})", of_its_side[i].second, of_its_side[i].first->id));
    if (of_its_side.size() > most_told)
        system_line(m, who, std::format("... and {} more.", of_its_side.size() - most_told));
    return nullptr;
}

void open_the_map(MapCopy& m, entt::entity who)
{
    auto const* const node = flights_of(m).nearest(m.key().map, point(m.place(who)), side_of(m, who), by_a_master);
    if (node == nullptr)
        return system_line(m, who, "No flight master of your side has its place here: .taxi with the name of one flies there.");
    learn_node(m, who, node->id);
    if (all_known(m, who).count() < 2)
        return system_line(m, who, "You know this node alone: .taxi learn all.");
    m.registry().emplace_or_replace<StandsForAMaster>(who, StandsForAMaster{node->id});
    talk(m, who, m.ref(who).guid, node->id);
}

void learn(MapCopy& m, entt::entity who, std::string_view what)
{
    if (what.empty())
        return system_line(m, who, ".taxi learn all, or the name or the number of a node");
    if (what != "all")
    {
        if (auto const* const node = node_named(m, who, what))
            system_line(m, who, learn_node(m, who, node->id) ? "You know this node now." : "You knew this node already.");
        return;
    }
    std::size_t count = 0;
    for (auto const& [id, node] : flights_of(m).nodes())
        count += gamedata::Flights::serves(node, side_of(m, who)) && learn_node(m, who, id) ? 1U : 0U;
    system_line(m, who, std::format("{} new nodes.", count));
}

void fly_to(MapCopy& m, entt::entity who, std::string_view where)
{
    constexpr double anywhere = 1e6;
    auto const& flights = flights_of(m);
    auto const* const to = node_named(m, who, where);
    if (to == nullptr)
        return;
    auto const* const from = flights.nearest(m.key().map, point(m.place(who)), side_of(m, who), anywhere);
    if (from == nullptr)
        return system_line(m, who, "No flight leaves from this map.");
    if (from == to)
        return system_line(m, who, words_of(TaxiReply::same_node));
    auto const nodes = flights.route(from->id, to->id, side_of(m, who), [](std::uint32_t) { return true; });
    if (nodes.empty())
        return system_line(m, who, words_of(TaxiReply::no_path));
    FlightRequest const request{.nodes = nodes, .visited = false};
    auto reply = flight_refusal(m, who, request);
    if (reply == TaxiReply::leaves && movement::distance(from->at, point(m.place(who))) > by_a_master &&
        send_to(m, who, {.map = from->map, .place = {from->at.x, from->at.y, from->at.z, m.place(who).orientation}}) != Sent::yes)
        return;
    if (reply == TaxiReply::leaves)
        reply = take_off(m, who, request);
    if (reply != TaxiReply::leaves)
        return system_line(m, who, words_of(reply));
    if (auto const facts = flight_facts(m, who))
        system_line(m, who, std::format("{} seconds, {} path{}, {} copper.", facts->ms / 1000, facts->paths, facts->paths == 1 ? "" : "s", facts->price));
}

void taxi(MapCopy& m, entt::entity who, Arguments& words)
{
    if (flights_of(m).nodes().empty())
        return system_line(m, who, "The flights are in the client's data, which are not here: cm extract.");
    auto const all = words.rest();
    if (all.empty())
        return open_the_map(m, who);
    auto const first = words.word();
    if (first == "learn")
        return learn(m, who, words.rest());
    if (all == "stop")
    {
        if (!land_at_the_next_node(m, who))
            system_line(m, who, "You are not flying.");
        return;
    }
    fly_to(m, who, all);
}

} // namespace

bool knows_node(MapCopy const& m, entt::entity who, std::uint32_t node)
{
    return std::ranges::contains(m.registry().get<Character>(who).rows.character_taxi_node, static_cast<std::int32_t>(node), &link::msg::gen::CharacterTaxiNodeRow::node_id);
}

bool learn_node(MapCopy& m, entt::entity who, std::uint32_t node)
{
    if (knows_node(m, who, node))
        return false;
    m.registry().get<Character>(who).rows.character_taxi_node.push_back({.node_id = static_cast<std::int32_t>(node)});
    return true;
}

void flight_masters(Subjects& to)
{
    to.enters(&enter);
    to.saves(&save);
    to.packet(Opcode::CMSG_TAXINODE_STATUS_QUERY, &on_status);
    to.packet(Opcode::CMSG_TAXIQUERYAVAILABLENODES, &on_map);
    to.packet(Opcode::CMSG_ENABLETAXI, &on_map);
    to.packet(Opcode::CMSG_ACTIVATETAXI, &on_activate<&client::read_activate_taxi>);
    to.packet(Opcode::CMSG_ACTIVATETAXIEXPRESS, &on_activate<&client::read_activate_taxi_express>);
    to.command({"taxi", &taxi});
}

} // namespace cm::map::world
