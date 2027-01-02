// SPDX-License-Identifier: MIT
#include "map/World.h"

#include "map/world/Afar.h"
#include "map/world/AuraDisplay.h"
#include "map/world/Controllers.h"
#include "map/world/Controls.h"
#include "map/world/Groups.h"
#include "map/world/Happenings.h"
#include "map/world/Mail.h"
#include "map/world/Shared.h"
#include "map/world/StatFields.h"
#include "map/world/Stats.h"
#include "map/world/Sight.h"
#include "map/world/Trade.h"
#include "map/world/Travel.h"

#include <algorithm>
#include <array>
#include <utility>

namespace cm::map
{

using client::VersionOf;
using world::Client;
using world::MapCopy;
using world::MapKey;
using world::Player;
using world::Shared;
using world::Step;

// --- What its maps share ---

void world::Shared::send(std::vector<std::uint64_t> sessions, client::Opcode opcode, Bytes body)
{
    std::erase(sessions, no_session);
    if (sessions.empty())
        return;
    if (holds)
        held.push_back({.sessions = std::move(sessions), .opcode = opcode, .body = std::move(body)});
    else
        handlers.send(sessions, opcode, body);
}

void world::Shared::release()
{
    holds = false;
    for (auto const& one : held)
        handlers.send(one.sessions, one.opcode, one.body);
    held.clear();
}

std::optional<std::uint64_t> world::Shared::session_of(Guid guid) const
{
    auto const at = players.find(guid);
    if (at == players.end())
        return std::nullopt;
    auto const& m = *at->second;
    return m.registry().get<Client>(m.find(guid)).session;
}

world::Shared& world::shared_of(World& world)
{
    return *world.m_shared;
}

namespace
{

struct Found
{
    MapCopy* map = nullptr;
    entt::entity entity = entt::null;
    explicit operator bool() const noexcept { return map != nullptr; }
};

Found find(Shared const& shared, Guid guid)
{
    auto const at = shared.players.find(guid);
    return at == shared.players.end() ? Found{} : Found{at->second, at->second->find(guid)};
}

} // namespace

World::World(link::Expansion version, std::shared_ptr<Tables const> tables, cm::log::Log& log, Handlers handlers, WorldRules rules)
{
    VersionOf const scope{version};
    m_shared = std::make_unique<Shared>(Shared{.version = version, .tables = std::move(tables), .log = log, .handlers = std::move(handlers), .rules = rules});
}

World::~World() = default;

std::size_t World::size() const noexcept
{
    return m_shared->players.size();
}

link::Expansion World::version() const noexcept
{
    return m_shared->version;
}

void World::set_tables(std::shared_ptr<Tables const> tables)
{
    m_shared->tables = std::move(tables);
    settle_companions();
}

void World::settle_companions()
{
    auto const* const magic = m_shared->tables ? m_shared->tables->magic(m_shared->version) : nullptr;
    if (m_shared->own && magic != nullptr)
        m_shared->companions.emplace(magic->spells, m_shared->own->companions);
    else
        m_shared->companions.reset();
}

void World::set_rules(rules::Rules const& rules)
{
    using enum rules::Rule;
    VersionOf const scope{m_shared->version};
    auto const before = std::exchange(m_shared->game, rules);
    auto const changed = [&](auto... rule) { return ((before.of(rule) != rules.of(rule)) || ...); };
    if (changed(sight_distance, sight_margin, death_living_distance))
        for (auto const& [guid, map] : m_shared->players) // those who stand still too
            map->look_again(map->find(guid));
    if (changed(combat_fist_speed, power_rune_time))
        for (auto const& [guid, map] : m_shared->players)
            world::refresh_stats(*map, map->find(guid));
    if (changed(regen_mana, regen_energy, power_rage_loss, power_runic_loss)) // their clients count too
        for (auto const& [guid, map] : m_shared->players)
            if (auto const who = map->find(guid); auto const* const stats = world::stats_of(*map, who))
                world::show_regeneration(*map, who, *stats);
}

void World::set_game(std::shared_ptr<rules::Game const> game)
{
    VersionOf const scope{m_shared->version};
    set_rules(game->rules);
    auto const before = std::exchange(m_shared->own, std::move(game));
    settle_companions();
    auto const& now = *m_shared->own;
    auto const& original = rules::original_game(m_shared->version);
    bool const other_looks = (before ? before->forms : original.forms) != now.forms;
    bool const other_bodies = (before ? before->bodies : original.bodies) != now.bodies;
    bool const other_avoidance = (before ? before->avoidance : original.avoidance) != now.avoidance;
    bool const other_companions = (before ? before->companions : original.companions) != now.companions;
    for (auto const& [guid, map] : m_shared->players) // the spells of a form: when it is taken again
    {
        if (other_looks)
            world::show_looks(*map, map->find(guid));
        if (other_bodies)
            world::show_body(*map, map->find(guid), true);
        if (other_avoidance)
            world::refresh_stats(*map, map->find(guid));
        if (other_companions) // 2.4.3: a state says what is refused
            world::refresh_controls(*map, map->find(guid));
    }
    for (auto const& [guid, map] : m_shared->players)
        world::tell_what_its_level_takes(*map, map->find(guid));
}

// --- In and out ---

bool World::enter(std::uint64_t session, Character character, link::msg::AccountFact const& account, Clock::time_point now)
{
    auto& shared = *m_shared;
    VersionOf const scope{shared.version};
    shared.now = now;
    auto const& who = character.identity;
    auto const guid = who.guid;
    auto const race = shared.tables->race(shared.version, who.race);
    if (!race)
        return false;
    remove(guid);
    auto const& at = character.place;
    MapKey const key{.map = static_cast<std::uint32_t>(at.map_id), .copy = 0};
    auto& m = world::map_of(shared, key);
    auto fields = make_fields(character, *race, shared.start_stats().of(shared.version, who.race, who.class_id), shared.game);
    auto const body = world::body_of(shared, fields.get(client::Field::UNIT_FIELD_DISPLAYID));
    fields.set_float(client::Field::OBJECT_FIELD_SCALE_X, body.size);
    fields.set_float(client::Field::UNIT_FIELD_BOUNDINGRADIUS, body.radius);
    fields.set_float(client::Field::UNIT_FIELD_COMBATREACH, body.reach);
    auto const entity = m.add(guid,
        {static_cast<float>(at.pos_x), static_cast<float>(at.pos_y), static_cast<float>(at.pos_z), static_cast<float>(at.orientation)},
        std::move(fields));
    auto& r = m.registry();
    r.emplace<Client>(entity, Client{.session = session, .account = account, .account_at = now});
    r.emplace<Player>(entity,
        Player{.side = race->side, .languages = languages_of(who.race), .zone = static_cast<std::uint32_t>(at.zone_id), .entered = now});
    r.emplace<world::Sight>(entity);
    shared.names.known[guid] = who;
    shared.players[guid] = &m;
    r.emplace<Character>(entity, std::move(character));
    for (auto const hook : shared.subjects.entering())
        hook(m, entity);
    for (auto const hook : shared.subjects.landing())
        hook(m, entity);
    world::appear(m, entity, world::Entry::login);
    world::tell_happenings(shared);
    return true;
}

void World::remove(Guid guid)
{
    auto const at = find(*m_shared, guid);
    if (!at)
        return;
    VersionOf const scope{m_shared->version};
    for (auto const hook : m_shared->subjects.leaving())
        hook(*at.map, at.entity);
    at.map->remove(at.entity);
    m_shared->players.erase(guid);
    world::tell_happenings(*m_shared);
    if (m_shared->road.erase(guid) == 0 && at.map->is_deserted())
        m_shared->maps.erase(at.map->key());
}

void World::set_account(Guid guid, link::msg::AccountFact const& account, Clock::time_point now)
{
    if (auto const at = find(*m_shared, guid))
    {
        auto& its = at.map->registry().get<Client>(at.entity);
        its.account = account;
        its.account_at = now;
    }
}

void World::packet(Guid guid, std::uint16_t number, std::span<const std::uint8_t> body, Clock::time_point now)
{
    auto const at = find(*m_shared, guid);
    if (!at)
        return;
    VersionOf const scope{m_shared->version};
    m_shared->now = now;
    if (!world::hears_its_client(*at.map, at.entity, number))
        return;
    auto const where = world::is_on_the_road(*at.map, at.entity) ? world::On::the_road_too : world::On::a_map;
    if (auto const handler = m_shared->subjects.find(number, where))
        handler(*at.map, at.entity, {.number = number, .body = body});
    world::tell_happenings(*m_shared);
}

// --- A turn ---

void World::release(Clock::time_point now)
{
    VersionOf const scope{m_shared->version};
    m_shared->now = now;
    world::release_due(*m_shared);
}

std::optional<Clock::time_point> World::next_release() const
{
    return world::next_due(*m_shared);
}

void World::turn(Clock::time_point now)
{
    auto& shared = *m_shared;
    VersionOf const scope{shared.version};
    shared.now = now;
    auto const run = [&](MapCopy& m, Step step) {
        for (auto const system : shared.subjects.steps(step))
        {
            system(m);
            if (step == Step::act)
                world::tell_happenings(shared);
        }
    };
    world::release_due(shared);
    shared.holds = true;
    for (auto const& [key, m] : shared.maps)
    {
        m->run_deadlines();
        run(*m, Step::act);
        run(*m, Step::sight);
    }
    shared.release();
    world::depart_all(shared);
    world::tell_happenings(shared);
    for (auto const& [key, m] : shared.maps)
        run(*m, Step::send);
    if (shared.handlers.lost)
        for (auto const guid : world::lost_on_the_road(shared))
            shared.handlers.lost(guid); // it is removed there
    for (auto const guid : std::exchange(shared.leaving, {}))
        shared.handlers.logged_out(guid); // it is removed there
}

void World::kept(Guid a, Guid b)
{
    VersionOf const scope{m_shared->version};
    world::trade_kept(*m_shared, a, b);
}

bool World::posted(Guid guid, link::msg::EconomyReply const* reply, Clock::time_point now)
{
    VersionOf const scope{m_shared->version};
    auto const at = find(*m_shared, guid);
    if (!at)
        return true;
    m_shared->now = now;
    auto const done = world::mail_done(*at.map, at.entity, reply);
    world::tell_happenings(*m_shared);
    return done;
}

void World::answered(Guid guid, std::uint64_t number, PostAnswer const& answer, Clock::time_point now)
{
    VersionOf const scope{m_shared->version};
    auto const at = find(*m_shared, guid);
    if (!at)
        return;
    m_shared->now = now;
    world::mail_answered(*at.map, at.entity, number, answer);
}

void World::noticed(Guid guid, link::msg::Notice const& notice)
{
    VersionOf const scope{m_shared->version};
    if (auto const at = find(*m_shared, guid))
        world::mail_noticed(*at.map, at.entity, notice);
}

void World::give_item_ids(std::uint64_t first, std::uint64_t last)
{
    m_shared->goods.ids.add(first, last);
}

std::uint64_t World::item_ids_left() const noexcept
{
    return m_shared->goods.ids.left();
}

void World::give_corpse_numbers(std::uint64_t first, std::uint64_t last)
{
    m_shared->bodies.numbers.add(first, last);
}

std::uint64_t World::corpse_numbers_left() const noexcept
{
    return m_shared->bodies.numbers.left();
}

// --- What is known of its players from outside ---

std::optional<Character> World::state(Guid guid, Clock::time_point now) const
{
    auto const at = find(*m_shared, guid);
    if (!at)
        return std::nullopt;
    VersionOf const scope{m_shared->version};
    m_shared->now = now;
    auto out = at.map->registry().get<Character>(at.entity);
    out.progress.health = at.map->get(at.entity, client::Field::UNIT_FIELD_HEALTH);
    for (auto const hook : m_shared->subjects.saving())
        hook(*at.map, at.entity, out);
    return out;
}

void World::each(std::function<void(Present const&)> const& tell) const
{
    for (auto const& [guid, m] : m_shared->players)
    {
        auto const entity = m->find(guid);
        auto const& character = m->registry().get<Character>(entity);
        auto const& player = m->registry().get<Player>(entity);
        auto const& place = m->place(entity);
        tell({.character = character, .level = character.progress.level, .map = m->key().map, .zone = player.zone, .x = place.x, .y = place.y, .z = place.z,
            .entered = player.entered});
    }
}

std::uint32_t World::account(Guid guid) const
{
    auto const at = find(*m_shared, guid);
    return at ? at.map->registry().get<Client>(at.entity).account.account : 0;
}

void World::named(client::NameAnswer const& who)
{
    VersionOf const scope{m_shared->version};
    answer_name(*m_shared, who);
}

void World::renamed(Guid guid)
{
    if (!m_shared->players.contains(guid))
        m_shared->names.known.erase(guid);
}

void World::set_guild(Guid guid, std::uint32_t guild, std::uint8_t rank)
{
    VersionOf const scope{m_shared->version};
    if (auto const at = find(*m_shared, guid))
        world::set_guild(*at.map, at.entity, guild, rank);
}

void World::set_group(Guid guid, std::uint32_t group, std::uint8_t subgroup, bool leads)
{
    VersionOf const scope{m_shared->version};
    if (auto const at = find(*m_shared, guid))
        world::set_group(*at.map, at.entity, {.group = group, .subgroup = subgroup}, leads);
}

std::optional<link::msg::GameFacts> World::facts(Guid guid) const
{
    VersionOf const scope{m_shared->version};
    auto const at = find(*m_shared, guid);
    return at ? std::optional{world::facts(*at.map, at.entity)} : std::nullopt;
}

std::optional<World::Afar> World::afar(Guid guid) const
{
    VersionOf const scope{m_shared->version};
    auto const at = find(*m_shared, guid);
    return at ? std::optional{world::afar_of(*at.map, at.entity)} : std::nullopt;
}

} // namespace cm::map
