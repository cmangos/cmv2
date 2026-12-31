// SPDX-License-Identifier: MIT
#include "social/core/Presence.h"

#include "social/core/Names.h"

#include <algorithm>

namespace cm::social
{

namespace msg = link::msg;

namespace
{

void erase_from(std::unordered_map<std::uint32_t, std::unordered_set<Guid>>& index, std::uint32_t key, Guid guid)
{
    auto const it = index.find(key);
    if (it == index.end())
        return;
    it->second.erase(guid);
    if (it->second.empty())
        index.erase(it);
}

} // namespace

Presence::Presence(std::chrono::milliseconds transit, std::chrono::milliseconds tombstone)
    : m_transit_time(transit), m_tombstone_time(tombstone)
{
}

PresenceResult Presence::enter(ProcessId map, msg::PlayerPresence const& player, Clock::time_point /*now*/,
                               Changes& changes, bool login)
{
    auto const guid = player.character;
    auto const tomb = m_tombstones.find(guid);
    if (tomb != m_tombstones.end() && player.epoch <= tomb->second.epoch)
    {
        ++m_counters.stale;
        return PresenceResult::stale;
    }
    auto const it = m_players.find(guid);
    if (it == m_players.end())
    {
        if (tomb != m_tombstones.end())
            m_tombstones.erase(tomb);
        Player fresh;
        fresh.guid = guid;
        fresh.account = player.account;
        fresh.map = map;
        fresh.route = {player.route.relay, player.route.session, guid};
        fresh.epoch = player.epoch;
        fresh.facts = player.facts;
        auto& added = m_players.emplace(guid, std::move(fresh)).first->second;
        index(added, {}, true);
        m_maps[map].insert(guid);
        if (login)
            changes.logins.push_back(guid);
    }
    else
    {
        auto& known = it->second;
        if (player.epoch < known.epoch)
        {
            ++m_counters.stale;
            return PresenceResult::stale;
        }
        if (known.map != map)
        {
            if (auto const held = m_maps.find(known.map); held != m_maps.end())
            {
                held->second.erase(guid);
                if (held->second.empty())
                    m_maps.erase(held);
            }
            m_maps[map].insert(guid);
            known.map = map;
        }
        known.account = player.account;
        auto const old_facts = std::move(known.facts);
        known.route = {player.route.relay, player.route.session, guid};
        known.epoch = player.epoch;
        known.facts = player.facts;
        end_transit(known);
        index(known, old_facts, false);
    }
    ++m_counters.entered;
    changes.entered.push_back(guid);
    return PresenceResult::applied;
}

PresenceResult Presence::leave(ProcessId /*map*/, Guid guid, Epoch epoch, msg::LeaveReason reason,
                               Clock::time_point now, Changes& changes)
{
    auto const it = m_players.find(guid);
    if (it == m_players.end())
    {
        auto const tomb = m_tombstones.find(guid);
        if (tomb != m_tombstones.end() && epoch <= tomb->second.epoch)
        {
            ++m_counters.stale;
            return PresenceResult::stale;
        }
        ++m_counters.unknown;
        return PresenceResult::unknown;
    }
    auto& player = it->second;
    if (epoch < player.epoch)
    {
        ++m_counters.stale;
        return PresenceResult::stale;
    }
    player.epoch = epoch;
    ++m_counters.left;
    if (reason == msg::LeaveReason::transfer_out)
        start_transit(player, now);
    else
    {
        remove(guid, now, changes);
        if (reason == msg::LeaveReason::logout)
            changes.quit.push_back(guid);
    }
    return PresenceResult::applied;
}

PresenceResult Presence::facts(ProcessId /*map*/, Guid guid, Epoch epoch, msg::GameFacts const& facts)
{
    auto const it = m_players.find(guid);
    if (it == m_players.end())
    {
        ++m_counters.unknown;
        return PresenceResult::unknown;
    }
    auto& player = it->second;
    if (epoch < player.epoch)
    {
        ++m_counters.stale;
        return PresenceResult::stale;
    }
    if (epoch > player.epoch)
    {
        // Facts of an epoch whose entry never came: the map sends its entry first, on the same link (FIFO).
        ++m_counters.unknown;
        return PresenceResult::unknown;
    }
    auto const old_facts = std::move(player.facts);
    player.facts = facts;
    index(player, old_facts, false);
    ++m_counters.facts;
    return PresenceResult::applied;
}

std::size_t Presence::resync(ProcessId map, std::span<const msg::PlayerPresence> players, Clock::time_point now,
                             Changes& changes)
{
    ++m_counters.resyncs;
    std::unordered_set<Guid> listed;
    std::size_t taken = 0;
    for (auto const& player : players)
    {
        if (enter(map, player, now, changes) == PresenceResult::applied)
        {
            ++taken;
            listed.insert(player.character);
        }
    }
    if (auto const held = m_maps.find(map); held != m_maps.end())
    {
        std::vector<Guid> missing;
        for (auto const guid : held->second)
        {
            if (!listed.contains(guid))
                missing.push_back(guid);
        }
        for (auto const guid : missing)
            start_transit(m_players.at(guid), now);
    }
    return taken;
}

void Presence::tick(Clock::time_point now, Changes& changes)
{
    std::vector<Guid> expired;
    for (auto const& [guid, until] : m_transit)
    {
        if (until <= now)
            expired.push_back(guid);
    }
    for (auto const guid : expired)
    {
        ++m_counters.transit_expired;
        remove(guid, now, changes);
    }
    if (now - m_last_purge >= std::chrono::seconds{10})
    {
        m_last_purge = now;
        std::erase_if(m_tombstones, [now](auto const& item) { return item.second.until <= now; });
    }
}

Player const* Presence::find(Guid guid) const
{
    auto const it = m_players.find(guid);
    return it == m_players.end() ? nullptr : &it->second;
}

Player const* Presence::find_name(std::string_view name) const
{
    auto const it = m_names.find(name_key(name));
    return it == m_names.end() || it->second.empty() ? nullptr : find(it->second.back());
}

std::vector<Guid> Presence::guids() const
{
    std::vector<Guid> out;
    out.reserve(m_players.size());
    for (auto const& [guid, player] : m_players)
        out.push_back(guid);
    return out;
}

std::vector<Guid> Presence::in_zone(std::uint32_t zone) const
{
    auto const it = m_zones.find(zone);
    if (it == m_zones.end())
        return {};
    std::vector<Guid> out{it->second.begin(), it->second.end()};
    std::ranges::sort(out);
    return out;
}

void Presence::index(Player& player, msg::GameFacts const& old_facts, bool is_new)
{
    auto key = name_key(player.facts.name);
    if (is_new || key != player.key)
    {
        if (!is_new)
            unname(player.key, player.guid);
        player.key = std::move(key);
        m_names[player.key].push_back(player.guid);
    }
    if (is_new)
        m_zones[player.facts.zone].insert(player.guid);
    else if (old_facts.zone != player.facts.zone)
    {
        erase_from(m_zones, old_facts.zone, player.guid);
        m_zones[player.facts.zone].insert(player.guid);
    }
}

void Presence::unname(std::string const& key, Guid guid)
{
    auto const it = m_names.find(key);
    if (it == m_names.end())
        return;
    std::erase(it->second, guid);
    if (it->second.empty())
        m_names.erase(it);
}

void Presence::start_transit(Player& player, Clock::time_point now)
{
    if (!player.in_transit)
        ++m_counters.transits;
    player.in_transit = true;
    player.transit_until = now + m_transit_time;
    m_transit[player.guid] = player.transit_until;
}

void Presence::end_transit(Player& player)
{
    if (!player.in_transit)
        return;
    player.in_transit = false;
    m_transit.erase(player.guid);
}

void Presence::remove(Guid guid, Clock::time_point now, Changes& changes)
{
    auto const it = m_players.find(guid);
    if (it == m_players.end())
        return;
    auto& player = it->second;
    unname(player.key, guid);
    erase_from(m_zones, player.facts.zone, guid);
    if (auto const held = m_maps.find(player.map); held != m_maps.end())
    {
        held->second.erase(guid);
        if (held->second.empty())
            m_maps.erase(held);
    }
    end_transit(player);
    m_tombstones[guid] = Tombstone{player.epoch, now + m_tombstone_time};
    ++m_counters.offline;
    changes.offline.push_back(guid);
    m_players.erase(it);
}

} // namespace cm::social
