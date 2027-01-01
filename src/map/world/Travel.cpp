// SPDX-License-Identifier: MIT
#include "map/world/Travel.h"

#include "game/client/packets/MoveOrders.h"
#include "game/client/packets/Transfer.h"
#include "map/world/Aboard.h"
#include "map/world/Afar.h"
#include "map/world/Bodies.h"
#include "map/world/Chat.h"
#include "map/world/Exploration.h"
#include "map/world/Film.h"
#include "map/world/Flights.h"
#include "map/world/Moves.h"
#include "map/world/Orders.h"
#include "map/world/Shared.h"
#include "map/world/Sight.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <numbers>
#include <utility>

namespace cm::map::world
{

using client::Opcode;
using gamedata::Places;

namespace
{

struct Going // at the end of the turn
{
    Destination to;
};

struct Journey // the last one
{
    Clock::time_point since;
    std::optional<Clock::time_point> until; // nothing: it is on the road
};

struct Ready // on the road: its client is, and its ship comes in a moment
{
};

struct Landing // on its own map
{
    std::uint32_t counter = 0; // of the order its client answers
};

bool inside(Place const& place)
{
    auto const good = [](float v) { return std::isfinite(v) && std::fabs(v) <= client::max_coordinate; };
    return good(place.x) && good(place.y) && good(place.z) && std::isfinite(place.orientation);
}

Sent refuse(MapCopy const& m, entt::entity who, std::uint32_t map, Sent why)
{
    switch (why)
    {
    case Sent::an_instance: // it knows its name, and says it in its language
        m.send(who, Opcode::SMSG_TRANSFER_ABORTED, client::write_transfer_aborted(map, client::TransferAborted::not_found));
        break;
    case Sent::no_such_map: system_line(m, who, std::format("There is no way to map {}.", map)); break;
    case Sent::no_such_place: system_line(m, who, "There is no such place."); break;
    case Sent::on_its_way: system_line(m, who, "You are already on your way."); break;
    case Sent::yes: break;
    }
    return why;
}

// The same player on another map: another entity, with all that the subjects say goes with it.
entt::entity move_over(MapCopy& from, entt::entity who, MapCopy& to, Place const& place, Journey const& journey)
{
    auto& shared = from.shared();
    auto const guid = from.ref(who).guid;
    auto fields = from.fields(who);
    fields.told(); // whoever sees it next is told all of them
    auto const entity = to.add(guid, place, std::move(fields));
    auto& r = to.registry();
    for (auto const carry : shared.subjects.carrying())
        carry(from.registry(), who, r, entity);
    r.emplace<Sight>(entity);
    r.emplace<Journey>(entity, journey);
    if (auto const zone = shared.tables->places(shared.version).map(to.key().map).zone; zone != 0)
        r.get<Player>(entity).zone = zone; // else the old one, until its client says: none would close its channels
    from.remove(who);
    shared.players[static_cast<Guid>(guid)] = &to;
    for (auto const hook : shared.subjects.landing())
        hook(to, entity);
    return entity;
}

void depart(MapCopy& m, entt::entity who, Destination const& to)
{
    auto& shared = m.shared();
    auto const guid = static_cast<Guid>(m.ref(who).guid);
    for (auto const hook : shared.subjects.departing())
        hook(m, who);
    std::optional<client::ByShip> by;
    if (to.by)
        by = client::ByShip{.ship = to.by->ship, .from = m.key().map};
    else
        step_off(m, who);
    auto const& said = to.by ? to.by->on : to.place;
    m.send(who, Opcode::SMSG_TRANSFER_PENDING, client::write_transfer_pending(to.map, by));
    m.send(who, Opcode::SMSG_NEW_WORLD, client::write_new_world({to.map, said.x, said.y, said.z, said.orientation}));
    auto& road = shared.road[guid];
    road = std::make_unique<MapCopy>(shared, MapKey{.map = to.map, .copy = 0});
    auto const entity = move_over(m, who, *road, to.place, {.since = m.now(), .until = {}});
    if (m.is_deserted())
        shared.maps.erase(m.key());
    changed(*road, entity);
    if (shared.handlers.moved)
        shared.handlers.moved(guid);
}

void arrive(Shared& shared, Guid guid)
{
    auto const at = shared.road.find(guid);
    auto& m = *at->second;
    auto const who = m.find(guid);
    std::optional<Destination> ashore;
    if (auto const* const aboard = m.registry().try_get<Aboard>(who))
    {
        auto const ship = its_ship(m, who);
        if (ship.berth == Berth::coming)
        {
            m.registry().emplace_or_replace<Ready>(who);
            return;
        }
        if (ship.berth == Berth::here)
            m.put(who, ship.place);
        else
        {
            ashore = aboard->ashore;
            step_off(m, who);
        }
    }
    auto const road = std::move(at->second); // it lasts until we are done
    shared.road.erase(at);
    auto journey = m.registry().get<Journey>(who);
    journey.until = m.now();
    auto& there = map_of(shared, m.key());
    auto const entity = move_over(*road, who, there, Place{m.place(who)}, journey);
    appear(there, entity, Entry::from_another_map);
    if (ashore)
        send_to(there, entity, *ashore);
}

// Its client is in the new world, where there is nothing yet.
void on_ready(MapCopy& m, entt::entity who, Packet const& /*empty*/)
{
    if (auto const guid = static_cast<Guid>(m.ref(who).guid); m.shared().road.contains(guid))
        arrive(m.shared(), guid);
}

void on_landed(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const ack = client::read_teleport_ack(packet.body);
    auto const* const landing = m.registry().try_get<Landing>(who);
    if (ack && landing != nullptr && ack->guid == m.ref(who).guid && ack->counter == landing->counter)
        m.registry().remove<Landing>(who);
}

// .go x y z [map]
void go(MapCopy& m, entt::entity who, Arguments& words)
{
    auto const x = words.number<float>();
    auto const y = words.number<float>();
    auto const z = words.number<float>();
    std::optional<std::uint32_t> map = m.key().map;
    if (!words.rest().empty())
        map = words.number<std::uint32_t>();
    if (!x || !y || !z || !map || !words.rest().empty())
        return system_line(m, who, ".go x y z [map]");
    send_to(m, who, {.map = *map, .place = {*x, *y, *z, m.place(who).orientation}});
}

// .tele stormwind
void tele(MapCopy& m, entt::entity who, Arguments& words)
{
    constexpr std::size_t most_told = 12;
    auto const& places = m.shared().tables->places(m.shared().version);
    auto const name = words.rest();
    if (places.named().empty())
        return system_line(m, who, "The names are in the client's data, which are not here: cm extract.");
    if (name.empty())
        return system_line(m, who, ".tele name of a flight master or of a graveyard");
    auto const found = places.find(name);
    if (found.empty())
        return system_line(m, who, "No flight master, no graveyard has this name.");
    if (found.size() == 1)
    {
        auto const& to = *found.front();
        send_to(m, who, {.map = to.map, .place = {to.x, to.y, to.z, m.place(who).orientation}});
        return;
    }
    system_line(m, who, "Which one?");
    for (std::size_t i = 0; i < std::min(found.size(), most_told); ++i)
        system_line(m, who, found[i]->name);
    if (found.size() > most_told)
        system_line(m, who, std::format("... and {} more.", found.size() - most_told));
}

} // namespace

Sent send_to(MapCopy& m, entt::entity who, Destination const& to)
{
    auto& r = m.registry();
    if (is_on_the_road(m, who) || r.all_of<Going>(who))
        return refuse(m, who, to.map, Sent::on_its_way);
    if (!inside(to.place))
        return refuse(m, who, to.map, Sent::no_such_place);
    auto there = to;
    constexpr auto turn = 2 * std::numbers::pi_v<float>;
    if (there.place.orientation = std::fmod(there.place.orientation, turn); there.place.orientation < 0)
        there.place.orientation += turn; // as a client says its own
    if (to.map != m.key().map)
    {
        auto const kind = m.shared().tables->places(m.shared().version).map(to.map).kind;
        if (kind != Places::Kind::world)
            return refuse(m, who, to.map, kind == Places::Kind::none ? Sent::no_such_map : Sent::an_instance);
        break_off_flight(m, who);
        r.emplace<Going>(who, Going{there});
        m.shared().going.push_back(static_cast<Guid>(m.ref(who).guid));
        return Sent::yes;
    }
    break_off_flight(m, who);
    auto const counter = next_order(m, who);
    r.emplace_or_replace<Landing>(who, Landing{counter});
    auto info = set_down(m, who, there.place);
    info.time = m.now_ms();
    sky_of_elsewhere(m, who);
    m.send(who, Opcode::MSG_MOVE_TELEPORT_ACK, client::write_teleport({.guid = m.ref(who).guid, .counter = counter}, info));
    return Sent::yes;
}

bool is_on_the_road(MapCopy const& m, entt::entity who)
{
    auto const* const journey = m.registry().try_get<Journey>(who);
    return journey != nullptr && !journey->until;
}

Clock::duration time_on_the_road(MapCopy const& m, entt::entity who)
{
    auto const* const journey = m.registry().try_get<Journey>(who);
    return journey == nullptr ? Clock::duration::zero() : journey->until.value_or(m.now()) - journey->since;
}

bool is_landing(MapCopy const& m, entt::entity who)
{
    return m.registry().all_of<Landing>(who);
}

MapCopy& map_of(Shared& shared, MapKey key)
{
    auto& map = shared.maps[key];
    if (!map)
    {
        map = std::make_unique<MapCopy>(shared, key);
        lay_bodies(*map);
        launch(*map);
    }
    return *map;
}

void appear(MapCopy& m, entt::entity who, Entry entry)
{
    auto& shared = m.shared();
    auto const& rows = m.registry().get<Character>(who);
    auto const& place = m.place(who);
    Tell const tell = [&](Opcode opcode, Bytes const& body) { m.send(who, opcode, body); };
    auto const now = std::chrono::system_clock::now();
    auto const sky = weather_at_arrival(m, who);
    auto const found = discovery_at_arrival(m, who);
    if (entry == Entry::login)
        tell_before(rows, sky, film_of(m, who), found, now, tell);
    else
        tell_before_again(rows, {m.key().map, place.x, place.y, place.z, place.orientation}, m.registry().get<Player>(who).zone, sky, found, now, tell);
    auto const near = create_self(m, who);
    for (auto const hook : shared.subjects.arriving())
        hook(m, who);
    // After its own: 3.3.5a's client reads the table of its player's auras to dress the others.
    for (auto const& one : near)
        for (auto const hook : shared.subjects.seeing())
            hook(m, who, one.entity);
}

void depart_all(Shared& shared)
{
    for (auto const guid : std::exchange(shared.going, {}))
    {
        auto const at = shared.players.find(guid);
        if (at == shared.players.end())
            continue; // out of the world meanwhile
        auto& m = *at->second;
        auto const who = m.find(guid);
        auto const* const going = m.registry().try_get<Going>(who);
        if (going == nullptr)
            continue; // out, and in again
        auto const to = going->to;
        m.registry().remove<Going>(who);
        if (!std::ranges::contains(shared.leaving, guid)) // its time was over in this very turn: it is saved here
            depart(m, who, to);
    }
    std::vector<Guid> ready;
    for (auto const& [guid, m] : shared.road)
        if (m->registry().all_of<Ready>(m->find(guid)))
            ready.push_back(guid);
    for (auto const guid : ready)
        arrive(shared, guid);
}

std::vector<Guid> lost_on_the_road(Shared const& shared)
{
    std::vector<Guid> out;
    for (auto const& [guid, m] : shared.road)
        if (time_on_the_road(*m, m->find(guid)) >= shared.rules.loading)
            out.push_back(guid);
    return out;
}

void travel(Subjects& to)
{
    to.packet(Opcode::MSG_MOVE_WORLDPORT_ACK, &on_ready, On::the_road_too);
    to.packet(Opcode::MSG_MOVE_TELEPORT_ACK, &on_landed);
    to.command({"go", &go});
    to.command({"tele", &tele});
    to.carries<Client>();
    to.carries<Player>();
    to.carries<Character>();
}

} // namespace cm::map::world
