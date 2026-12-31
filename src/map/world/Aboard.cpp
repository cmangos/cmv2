// SPDX-License-Identifier: MIT
#include "map/world/Aboard.h"

#include "map/world/Clocks.h"
#include "map/world/Moves.h"
#include "map/world/Orders.h"
#include "map/world/Shared.h"
#include "map/world/Sight.h"
#include "map/world/Transports.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace cm::map::world
{

namespace
{

constexpr float farthest_aboard = 100;       // from the middle of the ship, on each axis; the farthest one saw: 50
constexpr std::uint32_t before_it_leaves = 150; // ms: a turn, and a little. The official servers: 11 to 97
constexpr std::uint32_t in_a_moment = 5000;  // ms

bool is_known(MapCopy const& m, entt::entity who, std::uint64_t ship)
{
    auto const* const sight = m.registry().try_get<Sight>(who);
    return sight != nullptr && contains(sight->seen, ship) && !std::ranges::contains(sight->appeared, ship, &Link::guid);
}

bool may_stand(float x, float y, float z) noexcept // no number: false
{
    return std::abs(x) <= farthest_aboard && std::abs(y) <= farthest_aboard && std::abs(z) <= farthest_aboard;
}

// On the ground, or in the water. Where nothing says it, it is believed.
bool is_ashore(MapCopy const& m, Place const& at)
{
    constexpr float a_step = 4;
    auto const* const terrain = m.shared().tables->terrain(m.shared().version);
    if (terrain == nullptr || terrain->map(m.key().map) == nullptr)
        return true;
    auto const floor = terrain->at(m.key().map, at.x, at.y, at.z + a_step);
    if (floor.ground == terrain::Ground::building || floor.ground == terrain::Ground::hole)
        return true;
    if (floor.water && at.z <= floor.water->level + 1)
        return true;
    return floor.ground == terrain::Ground::known && std::abs(at.z - floor.height) <= a_step;
}

// Where it goes back to if it loses its ship: where it last stood. Put on the deck at once (.go, brought back to life there), that was nowhere: the quay
// of its ship then, or the nearest graveyard of this map, for those that fly and never land.
Place shore_of(MapCopy const& m, entt::entity who, Ship const& ship)
{
    auto const from = m.registry().get<Motion>(who).ground;
    if (is_ashore(m, from))
        return from;
    if (auto const quay = quay_near(m, ship, from))
        return *quay;
    auto const& player = m.registry().get<Player>(who);
    auto const* const yard = m.shared().tables->graveyards(m.shared().version).nearest(m.key().map, player.zone, from.x, from.y, from.z, player.side);
    return yard != nullptr && yard->map == m.key().map ? Place{.x = yard->x, .y = yard->y, .z = yard->z, .orientation = from.orientation} : from;
}

float turned(float angle) noexcept // as a client says its own
{
    constexpr auto turn = 2 * std::numbers::pi_v<float>;
    angle = std::fmod(angle, turn);
    return angle < 0 ? angle + turn : angle;
}

Ship const* find_ship(MapCopy& m, std::uint64_t guid)
{
    auto const& ships = fleet_of(m.shared()).ships;
    auto const at = std::ranges::find(ships, guid, [](auto const& one) { return one->guid; });
    return at == ships.end() ? nullptr : at->get();
}

// Whether its ship is about to go to another map, and where it is then.
std::optional<Destination> crossing(MapCopy const& m, entt::entity who, Aboard const& its, Ship const& ship)
{
    auto const& path = ship.path;
    auto const leg = path.leg_at(m.now_ms());
    auto to = path.leg(leg);
    if (to.map == m.key().map)
    {
        to = path.leg((leg + 1) % path.legs());
        if (to.map == m.key().map || path.leg(leg).end_ms - (m.now_ms() % path.period_ms()) > before_it_leaves + one_way_ms(m, who))
            return std::nullopt;
    } // else it is there already: a turn came late
    return Destination{.map = to.map, .place = carried(place_of(path.at(to.start_ms)), its.on), .by = Passage{.ship = ship.entry, .on = its.on}};
}

// What is kept of it says that it is on a ship: there it is, if that one sails here now. Else it is where its map and its place say: where it boarded.
void enter(MapCopy& m, entt::entity who)
{
    auto& character = m.registry().get<Character>(who);
    auto& at = character.place;
    if (!at.transport_guid || !character.rows.character_taxi_path.empty()) // the link lets no half of it through
        return;
    launch(m); // it may have come since the last turn
    Place const on{.x = static_cast<float>(*at.transport_x), .y = static_cast<float>(*at.transport_y), .z = static_cast<float>(*at.transport_z), .orientation = static_cast<float>(*at.transport_o)};
    auto const there = std::isfinite(on.orientation) && may_stand(on.x, on.y, on.z) && find_ship(m, *at.transport_guid) != nullptr ? in_the_world(m, *at.transport_guid, on) : std::nullopt;
    if (!there)
        return;
    m.registry().emplace<Aboard>(who, Aboard{.ship = *at.transport_guid, .on = {.x = on.x, .y = on.y, .z = on.z, .orientation = turned(on.orientation)},
        .ashore = {.map = m.key().map, .place = m.place(who)}, .zone = static_cast<std::uint32_t>(at.zone_id)});
    m.put(who, *there);
    at.pos_x = there->x; // as its client is told before its creation
    at.pos_y = there->y;
    at.pos_z = there->z;
    at.orientation = there->orientation;
}

// Its ship and its place there; and where it boarded, for when that one is not there: the place of its ship is above the sea.
void save(MapCopy const& m, entt::entity who, Character& rows)
{
    auto const* const its = m.registry().try_get<Aboard>(who);
    if (its == nullptr)
    {
        rows.place.transport_guid.reset();
        rows.place.transport_x = rows.place.transport_y = rows.place.transport_z = rows.place.transport_o = std::nullopt;
        return;
    }
    rows.place.transport_guid = its->ship;
    rows.place.transport_x = its->on.x;
    rows.place.transport_y = its->on.y;
    rows.place.transport_z = its->on.z;
    rows.place.transport_o = its->on.orientation;
    rows.place.map_id = static_cast<std::int32_t>(its->ashore.map);
    rows.place.pos_x = its->ashore.place.x;
    rows.place.pos_y = its->ashore.place.y;
    rows.place.pos_z = its->ashore.place.z;
}

} // namespace

bool is_aboard(MapCopy const& m, entt::entity who)
{
    return m.registry().all_of<Aboard>(who);
}

Link ship_of(MapCopy const& m, entt::entity who)
{
    auto const* const its = m.registry().try_get<Aboard>(who);
    if (its == nullptr)
        return {};
    auto const ship = m.find(its->ship);
    return ship == entt::null ? Link{} : Link{its->ship, ship};
}

Place footing(MapCopy const& m, entt::entity who)
{
    auto const* const its = m.registry().try_get<Aboard>(who);
    return its == nullptr ? m.place(who) : its->on;
}

std::optional<client::TransportPlace> berth_of(MapCopy const& m, entt::entity who)
{
    auto const* const its = m.registry().try_get<Aboard>(who);
    if (its == nullptr)
        return std::nullopt;
    return client::TransportPlace{.guid = its->ship, .x = its->on.x, .y = its->on.y, .z = its->on.z, .orientation = its->on.orientation, .time = m.now_ms()};
}

Place carried(Place const& ship, Place const& on) noexcept
{
    auto const c = std::cos(ship.orientation);
    auto const s = std::sin(ship.orientation);
    return {.x = ship.x + (on.x * c) - (on.y * s), .y = ship.y + (on.x * s) + (on.y * c), .z = ship.z + on.z, .orientation = turned(ship.orientation + on.orientation)};
}

Place put_on(Place const& ship, Place const& in_the_world) noexcept
{
    auto const c = std::cos(ship.orientation);
    auto const s = std::sin(ship.orientation);
    auto const x = in_the_world.x - ship.x;
    auto const y = in_the_world.y - ship.y;
    return {.x = (x * c) + (y * s), .y = (y * c) - (x * s), .z = in_the_world.z - ship.z, .orientation = turned(in_the_world.orientation - ship.orientation)};
}

std::optional<Place> in_the_world(MapCopy const& m, std::uint64_t ship, Place const& on)
{
    auto const at = m.find(ship);
    auto const* const its = at == entt::null ? nullptr : m.registry().try_get<Sailing>(at);
    if (its == nullptr)
        return std::nullopt;
    auto const now = its->ship->path.at(m.now_ms());
    return now.map == m.key().map ? std::optional{carried(place_of(now), on)} : std::nullopt; // it may have left since the last turn
}

bool board(MapCopy& m, entt::entity who, client::MovementInfo& said)
{
    auto& r = m.registry();
    auto const& on = said.transport;
    auto const ship = m.find(on.guid);
    auto* const sailing = ship == entt::null ? nullptr : r.try_get<Sailing>(ship);
    if (sailing == nullptr || !is_known(m, who, on.guid) || !may_stand(on.x, on.y, on.z))
        return false;
    auto* its = r.try_get<Aboard>(who);
    bool const boards = its == nullptr || its->ship != on.guid;
    if (its == nullptr)
    {
        its = &r.emplace<Aboard>(who, Aboard{.ship = on.guid, .on = {}, .ashore = {.map = m.key().map, .place = shore_of(m, who, *sailing->ship)}, .zone = r.get<Player>(who).zone});
        if (std::ranges::none_of(r.view<Aboard>(), [&](entt::entity one) { return one != who && r.get<Aboard>(one).ship == on.guid; }))
            sailing->place = place_of(sailing->ship->path.at(m.now_ms())); // nobody was aboard: it is a second old
    }
    its->ship = on.guid;
    its->on = {.x = on.x, .y = on.y, .z = on.z, .orientation = on.orientation};
    // What it says of its place in the world is not looked at: just come from another map, its client does not know it yet.
    auto const place = carried(sailing->place, its->on);
    said.x = place.x;
    said.y = place.y;
    said.z = place.z;
    said.orientation = place.orientation;
    if (boards)
        show_with_its_ship(m, who);
    return true;
}

void step_off(MapCopy& m, entt::entity who)
{
    m.registry().remove<Aboard>(who);
}

void move_aboard(MapCopy& m, entt::entity who, Place const& in_the_world)
{
    if (auto const ship = ship_of(m, who); ship.guid != 0)
        m.registry().get<Aboard>(who).on = put_on(m.registry().get<Sailing>(ship.entity).place, in_the_world);
}

void carry_passengers(MapCopy& m)
{
    auto& r = m.registry();
    std::vector<Link> all;
    for (auto const who : r.view<Aboard>())
        all.push_back({m.ref(who).guid, who});
    if (all.empty())
        return;
    std::ranges::sort(all, {}, &Link::guid);
    for (auto const& one : all)
        if (auto const ship = ship_of(m, one.entity); ship.guid != 0)
            if (auto& its = r.get<Sailing>(ship.entity); its.ship->path.leg(its.ship->path.leg_at(m.now_ms())).map == m.key().map) // else where it was last
                its.place = place_of(its.ship->path.at(m.now_ms()));
    for (auto const& one : all)
    {
        auto const who = one.entity;
        auto const ship = ship_of(m, who);
        if (ship.guid == 0)
            continue;
        auto const its = r.get<Aboard>(who);
        auto const before = m.place(who);
        auto const now = carried(r.get<Sailing>(ship.entity).place, its.on);
        m.put(who, now);
        r.get<Motion>(who).top += now.z - before.z; // it falls from where its ship is
        auto const to = crossing(m, who, its, *r.get<Sailing>(ship.entity).ship);
        if (!to)
            continue;
        if (!stands_rooted(m, who))
            order_root(m, who, true); // its client's last step is the one we know
        if (send_to(m, who, *to) != Sent::yes)
            send_to(m, who, its.ashore);
    }
}

void put_ashore(MapCopy& m, std::uint64_t ship)
{
    auto& r = m.registry();
    std::vector<entt::entity> all;
    for (auto&& [who, its] : r.view<Aboard>().each())
        if (its.ship == ship)
            all.push_back(who);
    for (auto const who : all)
    {
        auto const to = r.get<Aboard>(who).ashore;
        step_off(m, who);
        send_to(m, who, to);
    }
}

Arrival its_ship(MapCopy& road, entt::entity who)
{
    auto const& its = road.registry().get<Aboard>(who);
    auto const* const ship = find_ship(road, its.ship);
    if (ship == nullptr)
        return {};
    auto const& path = ship->path;
    auto const clock = road.now_ms();
    auto const leg = path.leg_at(clock);
    if (path.leg(leg).map == road.key().map)
        return {.berth = Berth::here, .place = carried(place_of(path.at(clock)), its.on)};
    bool const comes = path.leg((leg + 1) % path.legs()).map == road.key().map && path.leg(leg).end_ms - (clock % path.period_ms()) <= in_a_moment;
    return {.berth = comes ? Berth::coming : Berth::gone, .place = {}};
}

void aboard(Subjects& to)
{
    to.carries<Aboard>();
    to.enters(&enter);
    to.saves(&save);
}

} // namespace cm::map::world
