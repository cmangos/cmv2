// SPDX-License-Identifier: MIT
#include "map/world/Transports.h"

#include "map/world/Aboard.h"
#include "map/world/Clocks.h"
#include "map/world/Shared.h"
#include "map/world/Sight.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <numbers>
#include <utility>

namespace cm::map::world
{

using client::Field;
using link::Expansion;
using namespace std::chrono_literals;

namespace
{

constexpr std::uint8_t ship_type = 15;   // of the clients' game objects
constexpr std::uint32_t may_be_boarded = 0x28; // the flags of all the official ones; without 0x08 nobody can
constexpr auto between_looks = 1s;

struct Lookout // of a map: who stands still sees the ships that come
{
    Clock::time_point next{};
};

rules::Game const& game_of(Shared const& shared)
{
    return shared.own ? *shared.own : rules::original_game(shared.version);
}

std::shared_ptr<Ship const> build(Shared const& shared, std::uint32_t entry, gamedata::ShipKind const& kind)
{
    auto const nodes = shared.tables->transports(shared.version).ship(kind.path);
    return std::make_shared<Ship const>(Ship{.entry = entry, .guid = std::uint64_t{client::transport_guid_high(shared.version, true)} << 48U | entry, .kind = kind,
        .nodes = {nodes.begin(), nodes.end()}, .path = movement::ShipPath{nodes, static_cast<float>(kind.speed), static_cast<float>(kind.acceleration)}});
}

client::ObjectLook look_of(Ship const& ship)
{
    return {.entry = ship.entry, .display = ship.kind.display, .scale = 1, .flags = may_be_boarded, .faction = 0,
        .level = client::since(Expansion::wotlk) ? ship.path.period_ms() : 0, .type = ship_type};
}

bool is_on(MapCopy const& m, Ship const& ship)
{
    return ship.path.leg(ship.path.leg_at(m.now_ms())).map == m.key().map;
}

// They all are where they are by now, those that left are gone, those aboard went with them.
void sail(MapCopy& m)
{
    launch(m);
    auto const& fleet = fleet_of(m.shared());
    auto& r = m.registry();
    std::vector<entt::entity> gone;
    for (auto&& [entity, its] : r.view<Sailing>().each())
        if (!is_on(m, *its.ship) || !std::ranges::contains(fleet.ships, its.ship))
            gone.push_back(entity);
    carry_passengers(m);
    for (auto const entity : gone)
    {
        put_ashore(m, m.ref(entity).guid);
        vanish(m, entity);
    }
}

void look_out(MapCopy& m)
{
    auto& r = m.registry();
    if (auto& its = r.ctx().emplace<Lookout>(); its.next <= m.now())
        its.next = m.now() + between_looks;
    else
        return;
    if (r.view<Sailing>().empty())
        return;
    for (auto&& [entity, its] : r.view<Sailing>().each())
    {
        its.place = place_of(its.ship->path.at(m.now_ms()));
        m.put(entity, its.place);
    }
    std::vector<Link> viewers;
    for (auto const who : r.view<Sight>())
        viewers.push_back({m.ref(who).guid, who});
    for (auto const& one : viewers)
        look_for_ships(m, one);
}

} // namespace

Fleet const& fleet_of(Shared& shared)
{
    auto& fleet = shared.fleet;
    if (fleet.made && fleet.tables == shared.tables && fleet.own == shared.own)
        return fleet;
    std::vector<std::shared_ptr<Ship const>> ships;
    for (auto const& [entry, kind] : game_of(shared).ships)
    {
        auto ship = build(shared, entry, kind);
        if (ship->path.period_ms() == 0)
            continue; // its way is not known
        auto const before = std::ranges::find(fleet.ships, entry, [](auto const& one) { return one->entry; });
        bool const same = before != fleet.ships.end() && (*before)->kind == kind && (*before)->nodes == ship->nodes;
        ships.push_back(same ? *before : std::move(ship));
    }
    fleet = Fleet{.tables = shared.tables, .own = shared.own, .made = true, .ships = std::move(ships)};
    return fleet;
}

Place place_of(movement::ShipPath::Ship const& at) noexcept
{
    return {.x = at.at.x, .y = at.at.y, .z = at.at.z, .orientation = at.facing};
}

void launch(MapCopy& m)
{
    for (auto const& ship : fleet_of(m.shared()).ships)
    {
        if (!is_on(m, *ship) || m.find(ship->guid) != entt::null)
            continue;
        auto const place = place_of(ship->path.at(m.now_ms()));
        client::PlacedObject placed;
        placed.guid = ship->guid;
        Fields fields;
        fields.take(client::object_values(placed, look_of(*ship)).all());
        auto const entity = m.add(ship->guid, place, std::move(fields));
        m.told(entity);
        m.registry().emplace<Sailing>(entity, Sailing{.ship = ship, .place = place});
        m.registry().ctx().emplace<Lookout>().next = {}; // at the end of this turn
    }
}

void look_for_ships(MapCopy& m, Link const& viewer)
{
    auto& r = m.registry();
    if (!r.all_of<Sight>(viewer.entity) || r.view<Sailing>().empty())
        return;
    auto const near = yards_of(m, rules::Rule::sight_transport);
    auto const far = near + yards_of(m, rules::Rule::sight_margin);
    auto const here = m.place(viewer.entity);
    auto const its_own = ship_of(m, viewer.entity).guid;
    // Its own, or that of somebody it sees.
    auto const needs = [&](std::uint64_t ship) {
        return its_own == ship || std::ranges::any_of(r.get<Sight>(viewer.entity).seen, [&](Link const& one) { return ship_of(m, one.entity).guid == ship; });
    };
    std::vector<Link> ships;
    for (auto const entity : r.view<Sailing>())
        ships.push_back({m.ref(entity).guid, entity});
    std::ranges::sort(ships, {}, &Link::guid);
    for (auto const& ship : ships)
    {
        auto const& there = r.get<Sailing>(ship.entity).place;
        if (!contains(r.get<Sight>(viewer.entity).seen, ship.guid))
        {
            if (within(there, here, near) || its_own == ship.guid)
                see(m, viewer, ship);
        }
        else if (!within(there, here, far) && !needs(ship.guid))
            forget(m, viewer, ship);
    }
}

ShipTold ship_told(MapCopy const& m, entt::entity viewer, entt::entity ship)
{
    auto const& its = *m.registry().get<Sailing>(ship).ship;
    ShipTold out;
    auto& placed = out.placed;
    placed.guid = its.guid;
    placed.time_ms = m.now_ms() + one_way_ms(m, viewer);
    auto const period = its.path.period_ms();
    placed.progress = static_cast<std::uint16_t>(std::lround(static_cast<double>(placed.time_ms % period) * 0xFFFF / period));
    placed.rotation = {.x = 0, .y = 0, .z = 0, .w = 0};
    out.values = client::object_values(placed, look_of(its));
    placed.orientation = std::remainder(its.path.at(m.now_ms()).facing, 2 * std::numbers::pi_v<float>); // in the block alone, as the official servers
    return out;
}

std::optional<client::ObjectAnswer> ship_answer(Shared& shared, std::uint32_t entry)
{
    auto const& ships = game_of(shared).ships;
    auto const at = ships.find(entry);
    if (at == ships.end())
        return std::nullopt;
    auto const& kind = at->second;
    client::ObjectAnswer out{.entry = entry, .known = true, .type = ship_type, .display = kind.display, .name = kind.name, .icon = {}, .opening = {}, .closing = {}};
    out.fields[0] = kind.path;
    out.fields[1] = kind.speed;
    out.fields[2] = kind.acceleration;
    out.fields[5] = kind.rocks;
    return out;
}

void transports(Subjects& to)
{
    to.step(Step::act, &sail);
    to.step(Step::sight, &look_out);
}

} // namespace cm::map::world
