// SPDX-License-Identifier: MIT
#include "map/world/Sight.h"

#include "game/client/packets/Death.h"
#include "game/client/packets/Inventory.h"
#include "game/client/packets/Update.h"
#include "map/Version.h"
#include "map/world/Aboard.h"
#include "map/world/Bodies.h"
#include "map/world/Death.h"
#include "map/world/Flights.h"
#include "map/world/Ground.h"
#include "map/world/Inventory.h"
#include "map/world/Moves.h"
#include "map/world/Retention.h"
#include "map/world/Objects.h"
#include "map/world/Shared.h"
#include "map/world/Speeds.h"
#include "map/world/Transports.h"

#include <algorithm>
#include <utility>

namespace cm::map::world
{

using client::Opcode;
using link::Expansion;

namespace
{

constexpr std::size_t creations_per_update = 64;

void look(MapCopy& m, Link const& self)
{
    auto& r = m.registry();
    auto const seen = yards_of(m, rules::Rule::sight_distance);
    auto const kept = seen + yards_of(m, rules::Rule::sight_margin);
    auto const& here = m.place(self.entity);
    m.looked(self.entity);
    look_for_ships(m, self); // before those aboard
    auto const is_ship = [&](Link const& one) { return r.all_of<Sailing>(one.entity); };
    // Out of reach, or one of the two is of another world now: a ghost.
    auto const lost = [&](std::vector<Link> const& all, bool sees_it) {
        std::vector<Link> out;
        for (auto const& one : all)
            if (!is_ship(one) && ((!within(m.place(one.entity), here, kept) && !fades(m, sees_it ? one.entity : self.entity)) || !(sees_it ? may_see(m, self.entity, one.entity) : may_see(m, one.entity, self.entity))))
                out.push_back(one);
        return out;
    };
    auto const* const mine = r.try_get<Sight>(self.entity); // nothing: it looks at nothing
    auto const& by = r.get<Seen>(self.entity).by;
    if (mine != nullptr)
        for (auto const& one : lost(mine->seen, true))
            forget(m, self, one);
    for (auto const& one : lost(by, false))
        forget(m, one, self);
    // Most of a crowd is known already: that is read in its own lists, without a look at the others'.
    m.around(here, seen, [&](Link const& other) {
        if (other.entity == self.entity || is_ship(other))
            return;
        if (mine != nullptr && !contains(mine->seen, other.guid) && may_see(m, self.entity, other.entity))
            see(m, self, other);
        if (!contains(by, other.guid) && r.all_of<Sight>(other.entity) && may_see(m, other.entity, self.entity))
            see(m, other, self);
    });
}

void look_around(MapCopy& m)
{
    for (auto const& one : m.take_movers())
        if (m.registry().all_of<Sailing>(one.entity))
            m.looked(one.entity); // from farther, and not by the squares: Transports.cpp
        else
            look(m, one);
}

// How it is now, for one who comes to see it: a player, a corpse, an object, a ship.
template <Expansion E>
void write_creation(MapCopy const& m, entt::entity viewer, Link const& what, Bytes& body)
{
    if (m.registry().all_of<Sailing>(what.entity))
    {
        auto const told = ship_told(m, viewer, what.entity);
        client::write_create_object_head<E>(body, told.placed, 15);
        client::write_values(body, told.values.all());
        return;
    }
    if (m.registry().all_of<Corpse>(what.entity))
    {
        auto const& at = m.place(what.entity);
        client::write_create_corpse_block<E>(body, what.guid, at.x, at.y, at.z, at.orientation);
    }
    else if (auto const* const object = m.registry().try_get<Object>(what.entity))
        client::write_create_object_head<E>(body, object->placed, object->type);
    else if (auto const* const ground = m.registry().try_get<Ground>(what.entity))
    {
        constexpr std::uint8_t area = 6; // the clients' number of what is laid on the ground
        auto const& at = m.place(what.entity);
        client::write_create_still_block<E>(body, {.guid = what.guid, .type_id = area, .appears = true, .x = at.x, .y = at.y, .z = at.z, .orientation = ground->facing});
    }
    else
    {
        auto const flight = flight_of(m, what.entity);
        client::write_create_player_block<E>(body, what.guid, motion_now(m, what.entity), speeds_of(m, what.entity), flight ? &*flight : nullptr);
    }
    client::write_values(body, m.fields(what.entity).all(false));
}

bool has_a_ship(MapCopy const& m, std::span<Link const> all)
{
    return std::ranges::any_of(all, [&](Link const& one) { return m.registry().all_of<Sailing>(one.entity); });
}

template <Expansion E>
void tell_sight(MapCopy const& m, entt::entity who, std::vector<Link> const& appeared, std::vector<std::uint64_t> const& gone)
{
    std::size_t told = 0;
    do
    {
        auto const now = std::min(creations_per_update, appeared.size() - told);
        bool const with_gone = told == 0 && !gone.empty();
        Bytes body;
        client::write_update_head<E>(body, static_cast<std::uint32_t>(now + (with_gone ? 1 : 0)), has_a_ship(m, std::span{appeared}.subspan(told, now)));
        if (with_gone)
            client::write_out_of_range_block<E>(body, gone);
        for (std::size_t i = 0; i < now; ++i)
            write_creation<E>(m, who, appeared[told + i], body);
        told += now;
        m.send(who, Opcode::SMSG_UPDATE_OBJECT, std::move(body));
    } while (told < appeared.size());
    for (auto const& one : appeared)
        for (auto const hook : m.shared().subjects.seeing())
            hook(m, who, one.entity);
}

void tell_sights(MapCopy& m)
{
    in_version(m.shared().version, [&]<Expansion E>() {
        for (auto&& [who, sight] : m.registry().view<Sight>().each())
        {
            if (sight.gone.empty() && sight.appeared.empty())
                continue;
            tell_sight<E>(m, who, sight.appeared, sight.gone);
            sight.appeared.clear();
            sight.gone.clear();
        }
    });
}

void tell_fields(MapCopy& m)
{
    for (auto const& one : m.take_changed())
    {
        auto const& fields = m.fields(one.entity);
        if (m.registry().all_of<Client>(one.entity))
            tell_own(m, one.entity);
        if (fields.changed_for_others())
            if (auto to = watchers(m, one.entity, false); !to.empty())
            {
                Bytes body;
                in_version(m.shared().version, [&]<Expansion E>() { client::write_values_head<E>(body, one.guid); });
                client::write_values(body, fields.changes(false));
                m.send(std::move(to), Opcode::SMSG_UPDATE_OBJECT, std::move(body));
            }
        m.told(one.entity);
    }
}

void tell(MapCopy& m)
{
    tell_sights(m);
    tell_fields(m); // to those who were just told of them too
}

} // namespace

void see(MapCopy& m, Link const& who, Link const& what)
{
    auto& sight = m.registry().get<Sight>(who.entity);
    if (auto const ship = ship_of(m, what.entity); ship.guid != 0 && !contains(sight.seen, ship.guid))
        see(m, who, ship);
    insert(sight.seen, what);
    sight.appeared.push_back(what);
    insert(m.registry().get<Seen>(what.entity).by, who);
}

void forget(MapCopy& m, Link const& who, Link const& what)
{
    auto& sight = m.registry().get<Sight>(who.entity);
    erase(sight.seen, what.guid);
    erase(m.registry().get<Seen>(what.entity).by, who.guid);
    if (auto const* const client = m.registry().try_get<Client>(who.entity))
        withhold(m, what.entity, client->session);
    if (std::erase_if(sight.appeared, [&](Link const& one) { return one.guid == what.guid; }) == 0) // else its client never knew
        sight.gone.push_back(what.guid);
}

void show_with_its_ship(MapCopy& m, entt::entity passenger)
{
    auto const ship = ship_of(m, passenger).guid;
    Link const self{m.ref(passenger).guid, passenger};
    for (auto const& one : std::vector{m.registry().get<Seen>(passenger).by})
        if (auto const& its = m.registry().get<Sight>(one.entity); !contains(its.seen, ship) || std::ranges::contains(its.appeared, ship, &Link::guid))
        {
            forget(m, one, self);
            see(m, one, self);
        }
}

void vanish(MapCopy& m, entt::entity entity)
{
    auto const guid = m.ref(entity).guid;
    m.send(watchers(m, entity, false), Opcode::SMSG_DESTROY_OBJECT, client::write_destroy_object(guid));
    auto const by = m.registry().get<Seen>(entity).by;
    m.remove(entity);
    for (auto const& one : by)
        std::erase(m.registry().get<Sight>(one.entity).gone, guid);
}

std::vector<std::uint64_t> watchers(MapCopy const& m, entt::entity of, bool itself)
{
    auto const& r = m.registry();
    auto const guid = m.ref(of).guid;
    auto const& by = r.get<Seen>(of).by;
    std::vector<std::uint64_t> out;
    out.reserve(by.size() + 1);
    if (auto const* const client = itself ? r.try_get<Client>(of) : nullptr)
        out.push_back(client->session);
    for (auto const& one : by)
        if (std::ranges::find(r.get<Sight>(one.entity).appeared, guid, &Link::guid) == r.get<Sight>(one.entity).appeared.end())
            out.push_back(r.get<Client>(one.entity).session);
    return out;
}

std::vector<Link> create_self(MapCopy& m, entt::entity entity)
{
    // Those that are near already come in the same packet, as the official servers do. Beyond so many, at the end of the turn.
    std::vector<Link> near;
    if (auto* const sight = m.registry().try_get<Sight>(entity))
    {
        look(m, {m.ref(entity).guid, entity});
        auto& waiting = sight->appeared;
        auto const now = static_cast<std::ptrdiff_t>(std::min(creations_per_update, waiting.size()));
        near.assign(waiting.begin(), waiting.begin() + now);
        waiting.erase(waiting.begin(), waiting.begin() + now);
    }
    auto const& place = m.place(entity);
    client::Movement at;
    at.time_ms = m.now_ms();
    at.x = place.x;
    at.y = place.y;
    at.z = place.z;
    at.orientation = place.orientation;
    at.speeds = speeds_of(m, entity);
    if (auto const berth = berth_of(m, entity))
        at.transport = *berth;
    auto const first = std::ranges::stable_partition(near, [&](Link const& one) { return m.registry().all_of<Sailing>(one.entity); }).begin(); // of the others
    Bytes body;
    in_version(m.shared().version, [&]<Expansion E>() {
        client::write_update_head<E>(body, static_cast<std::uint32_t>(1 + item_count(m, entity) + near.size()), first != near.begin());
        for (auto it = near.begin(); it != first; ++it) // before who is aboard
            write_creation<E>(m, entity, *it, body);
        write_items<E>(m, entity, body); // before who has them
        client::write_create_self_block<E>(body, m.ref(entity).guid, at);
        client::write_values(body, m.fields(entity).all(true));
        for (auto it = first; it != near.end(); ++it)
            write_creation<E>(m, entity, *it, body);
    });
    m.send(entity, Opcode::SMSG_UPDATE_OBJECT, std::move(body));
    items_told(m, entity);
    m.told(entity);
    return near;
}

void forget_all(MapCopy& m, entt::entity entity)
{
    auto& r = m.registry();
    Link const self{m.ref(entity).guid, entity};
    for (auto const& one : std::vector{r.get<Seen>(entity).by})
        forget(m, one, self);
    if (auto const* const sight = r.try_get<Sight>(entity))
        for (auto const& one : sight->seen)
        {
            erase(r.get<Seen>(one.entity).by, self.guid);
            if (auto const* const client = r.try_get<Client>(entity))
                withhold(m, one.entity, client->session);
        }
}

void sight(Subjects& to)
{
    to.step(Step::sight, &look_around);
    to.step(Step::send, &tell);
}

} // namespace cm::map::world
