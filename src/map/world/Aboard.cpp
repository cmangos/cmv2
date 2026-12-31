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

// Where it boarded: the place of its ship is above the sea.
void save(MapCopy const& m, entt::entity who, Character& rows)
{
    auto const* const its = m.registry().try_get<Aboard>(who);
    if (its == nullptr)
        return;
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
    return its == nullptr ? std::nullopt : std::optional{carried(place_of(its->ship->path.at(m.now_ms())), on)};
}

bool board(MapCopy& m, entt::entity who, client::MovementInfo& said)
{
    auto& r = m.registry();
    auto const& on = said.transport;
    auto const ship = m.find(on.guid);
    auto* const sailing = ship == entt::null ? nullptr : r.try_get<Sailing>(ship);
    if (sailing == nullptr || !is_known(m, who, on.guid) || std::abs(on.x) > farthest_aboard || std::abs(on.y) > farthest_aboard || std::abs(on.z) > farthest_aboard)
        return false;
    auto* its = r.try_get<Aboard>(who);
    bool const boards = its == nullptr || its->ship != on.guid;
    if (its == nullptr)
    {
        its = &r.emplace<Aboard>(who, Aboard{.ship = on.guid, .on = {}, .ashore = {.map = m.key().map, .place = r.get<Motion>(who).ground}, .zone = r.get<Player>(who).zone});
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
    to.saves(&save);
}

} // namespace cm::map::world
