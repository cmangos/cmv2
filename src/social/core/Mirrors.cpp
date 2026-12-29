// SPDX-License-Identifier: MIT
#include "social/core/Mirrors.h"

#include <algorithm>
#include <optional>
#include <ranges>

namespace cm::social
{

namespace msg = link::msg;

namespace
{

constexpr auto release_period = std::chrono::seconds{1};

// Takes up to `count` values out of `from` into `to`, and returns them.
template <class T>
std::vector<T> take(std::set<T>& from, std::set<T>& to, std::size_t count)
{
    std::vector<T> out;
    while (!from.empty() && out.size() < count)
    {
        auto const value = *from.begin();
        from.erase(from.begin());
        to.insert(value);
        out.push_back(value);
    }
    return out;
}

} // namespace

msg::GroupMember const* GroupState::member(Guid guid) const
{
    auto const it = std::ranges::find(members, guid, &msg::GroupMember::character);
    return it == members.end() ? nullptr : &*it;
}

std::uint32_t GuildState::rights(Guid guid) const
{
    auto const member = members.find(guid);
    if (member == members.end())
        return 0;
    if (member->second == 0)
        return msg::guild_right::all;
    auto const rank = ranks.find(member->second);
    return rank == ranks.end() ? 0 : rank->second;
}

msg::GuildRank GuildState::rank_record(std::uint8_t rank) const
{
    msg::GuildRank out;
    out.rank = rank;
    if (auto const it = ranks.find(rank); it != ranks.end())
        out.rights = it->second;
    if (auto const it = rank_names.find(rank); it != rank_names.end())
        out.name = it->second;
    return out;
}

Mirrors::Mirrors(RealmId realm, MirrorLimits limits) : m_realm(realm), m_limits(limits) {}

// --- Presence -----------------------------------------------------------------------------------------------------

void Mirrors::entered(Guid guid)
{
    auto const [it, inserted] = m_characters.try_emplace(guid);
    if (!inserted)
        return; // known: a route change, nothing to load
    m_not_ready.insert(guid);
    m_want_profiles.insert(guid);
}

void Mirrors::offline(Guid guid)
{
    m_characters.erase(guid);
    m_not_ready.erase(guid);
    m_want_profiles.erase(guid);
    // A profile in flight is dropped when it comes (the character is not there any more).
}

// --- The link -----------------------------------------------------------------------------------------------------

void Mirrors::connected(std::span<const Guid> online)
{
    m_connected = true;
    m_retry_at = {};
    ++m_counters.revalidations;
    // What was in flight on the old link is lost: everything is asked again, with the versions held.
    m_loading_profiles.clear();
    m_loading_groups.clear();
    m_loading_guilds.clear();
    for (auto const guid : online)
    {
        m_characters.try_emplace(guid);
        m_want_profiles.insert(guid);
        if (!m_characters.at(guid).loaded)
            m_not_ready.insert(guid);
    }
    for (auto const& [id, group] : m_groups)
        m_want_groups.insert(id);
    for (auto const& [id, guild] : m_guilds)
        m_want_guilds.insert(id);
}

void Mirrors::disconnected()
{
    m_connected = false;
    m_want_profiles.insert(m_loading_profiles.begin(), m_loading_profiles.end());
    m_want_groups.insert(m_loading_groups.begin(), m_loading_groups.end());
    m_want_guilds.insert(m_loading_guilds.begin(), m_loading_guilds.end());
    m_loading_profiles.clear();
    m_loading_groups.clear();
    m_loading_guilds.clear();
    // The changes that waited: the next snapshots are newer than all of them.
    m_pending_groups.clear();
    m_pending_guilds.clear();
}

std::optional<msg::MirrorLoad> Mirrors::next_load(Clock::time_point now)
{
    if (!m_connected || now < m_retry_at)
        return std::nullopt;
    if (m_want_profiles.empty() && m_want_groups.empty() && m_want_guilds.empty())
        return std::nullopt;
    msg::MirrorLoad load;
    load.realm = m_realm;
    load.characters = take(m_want_profiles, m_loading_profiles, msg::mirror_load_characters);
    for (auto const id : take(m_want_groups, m_loading_groups, msg::mirror_load_groups))
    {
        auto const held = m_groups.find(id);
        load.groups.push_back(msg::MirrorVersion{id, held == m_groups.end() ? 0 : held->second.version});
    }
    for (auto const id : take(m_want_guilds, m_loading_guilds, msg::mirror_load_guilds))
    {
        auto const held = m_guilds.find(id);
        load.guilds.push_back(msg::MirrorVersion{id, held == m_guilds.end() ? 0 : held->second.version});
    }
    ++m_counters.loads;
    return load;
}

void Mirrors::failed(msg::MirrorLoad const& asked, Clock::time_point now)
{
    ++m_counters.failed;
    m_retry_at = now + m_limits.retry;
    for (auto const guid : asked.characters)
    {
        if (m_loading_profiles.erase(guid) > 0 && m_characters.contains(guid))
            m_want_profiles.insert(guid);
    }
    for (auto const& object : asked.groups)
    {
        if (m_loading_groups.erase(object.id) > 0)
            m_want_groups.insert(object.id);
    }
    for (auto const& object : asked.guilds)
    {
        if (m_loading_guilds.erase(object.id) > 0)
            m_want_guilds.insert(object.id);
    }
}

void Mirrors::loaded(msg::MirrorLoad const& asked, msg::MirrorLoaded const& reply, std::vector<Guid>& ready)
{
    ++m_counters.loaded;
    for (auto const& object : asked.groups)
        m_loading_groups.erase(object.id);
    for (auto const& object : asked.guilds)
        m_loading_guilds.erase(object.id);
    for (auto const guid : asked.characters)
        m_loading_profiles.erase(guid);

    // The objects first: the profiles then find them held.
    for (auto const& snapshot : reply.groups)
    {
        auto const held = m_groups.find(snapshot.group);
        if (held == m_groups.end() || snapshot.version >= held->second.version)
        {
            set_group(snapshot);
            ++m_counters.snapshots;
        }
    }
    for (auto const& snapshot : reply.guilds)
    {
        auto const held = m_guilds.find(snapshot.guild);
        if (held == m_guilds.end() || snapshot.version >= held->second.version)
        {
            set_guild(snapshot);
            ++m_counters.snapshots;
        }
    }
    for (auto const id : reply.gone_groups)
    {
        ++m_counters.gone;
        if (auto const held = m_groups.find(id); held != m_groups.end() && m_on_group)
        {
            auto const before = held->second;
            drop_group(id);
            m_on_group(&before, nullptr, nullptr);
        }
        drop_group(id);
        m_pending_groups.erase(id);
    }
    for (auto const id : reply.gone_guilds)
    {
        ++m_counters.gone;
        if (auto const held = m_guilds.find(id); held != m_guilds.end() && m_on_guild)
        {
            auto const before = held->second;
            drop_guild(id);
            m_on_guild(&before, nullptr, nullptr);
        }
        drop_guild(id);
        m_pending_guilds.erase(id);
    }
    // The profiles are of the same instant as the snapshots: before the changes that came meanwhile.
    for (auto const& profile : reply.profiles)
    {
        auto const it = m_characters.find(profile.character);
        if (it == m_characters.end())
            continue; // left the world meanwhile
        ++m_counters.profiles;
        auto& character = it->second;
        character.loaded = true;
        character.group = profile.found ? profile.group : 0;
        character.guild = profile.found ? profile.guild : 0;
        // The reply comes after every change it reflects: a version held below the profile's means one was lost.
        if (character.group != 0)
        {
            auto const held = m_groups.find(character.group);
            if (held == m_groups.end() ? !loading_group(character.group)
                                       : held->second.version < profile.group_version)
                want_group(character.group);
        }
        if (character.guild != 0)
        {
            auto const held = m_guilds.find(character.guild);
            if (held == m_guilds.end() ? !loading_guild(character.guild)
                                       : held->second.version < profile.guild_version)
                want_guild(character.guild);
        }
    }
    // What came meanwhile goes on top (an object asked that did not change came back as nothing: as held).
    for (auto const& object : asked.groups)
        replay_group(object.id);
    for (auto const& object : asked.guilds)
        replay_guild(object.id);

    check_ready(ready);
}

// --- Changes ------------------------------------------------------------------------------------------------------

void Mirrors::apply(msg::GroupChanged const& change, std::vector<Guid>& ready)
{
    auto const id = change.group;
    if (loading_group(id))
    {
        auto& pending = m_pending_groups[id];
        if (pending.changes.size() >= m_limits.buffered)
            pending.overflow = true;
        else
            pending.changes.push_back(change);
        ++m_counters.buffered;
        return;
    }
    auto const held = m_groups.find(id);
    if (held == m_groups.end())
    {
        // Not held: loaded only if it brings in a character in the world.
        if (change.change != msg::GroupChange::disbanded && change.change != msg::GroupChange::left &&
            change.character != 0 && m_characters.contains(change.character))
        {
            want_group(id);
            m_pending_groups[id].changes.push_back(change);
            ++m_counters.buffered;
        }
        else
            ++m_counters.ignored;
        return;
    }
    if (change.version <= held->second.version)
    {
        ++m_counters.stale;
        return;
    }
    if (!change_group(held->second, change))
    {
        m_pending_groups[id].changes.push_back(change);
        return;
    }
    check_ready(ready);
}

void Mirrors::apply(msg::GuildChanged const& change, std::vector<Guid>& ready)
{
    auto const id = change.guild;
    if (loading_guild(id))
    {
        auto& pending = m_pending_guilds[id];
        if (pending.changes.size() >= m_limits.buffered)
            pending.overflow = true;
        else
            pending.changes.push_back(change);
        ++m_counters.buffered;
        return;
    }
    auto const held = m_guilds.find(id);
    if (held == m_guilds.end())
    {
        if (change.change != msg::GuildChange::disbanded && change.change != msg::GuildChange::left &&
            change.character != 0 && m_characters.contains(change.character))
        {
            want_guild(id);
            m_pending_guilds[id].changes.push_back(change);
            ++m_counters.buffered;
        }
        else
            ++m_counters.ignored;
        return;
    }
    if (change.version <= held->second.version)
    {
        ++m_counters.stale;
        return;
    }
    if (!change_guild(held->second, change))
    {
        m_pending_guilds[id].changes.push_back(change);
        return;
    }
    check_ready(ready);
}

bool Mirrors::change_group(GroupState& group, msg::GroupChanged const& change)
{
    if (change.version != group.version + 1)
    {
        ++m_counters.gaps;
        want_group(group.id);
        return false;
    }
    ++m_counters.changes;
    std::optional<GroupState> before;
    if (m_on_group)
        before = group;
    group.version = change.version;
    auto const point = [this, id = group.id](Guid guid, std::uint32_t to) {
        auto const it = m_characters.find(guid);
        if (it == m_characters.end())
            return;
        if (to != 0 || it->second.group == id)
            it->second.group = to;
    };
    switch (change.change)
    {
    case msg::GroupChange::joined:
    {
        msg::GroupMember member{change.character, change.subgroup, change.flags, change.name};
        auto const it = std::ranges::find(group.members, change.character, &msg::GroupMember::character);
        if (it == group.members.end())
            group.members.push_back(member);
        else
            *it = member;
        point(change.character, group.id);
        break;
    }
    case msg::GroupChange::left:
        std::erase_if(group.members, [&](msg::GroupMember const& m) { return m.character == change.character; });
        point(change.character, 0);
        break;
    case msg::GroupChange::leader: group.leader = change.character; break;
    case msg::GroupChange::member:
        for (auto& member : group.members)
        {
            if (member.character == change.character)
            {
                member.subgroup = change.subgroup;
                member.flags = change.flags;
            }
        }
        break;
    case msg::GroupChange::raid: group.raid = change.raid; break;
    case msg::GroupChange::loot:
        group.loot_method = change.loot_method;
        group.loot_threshold = change.loot_threshold;
        group.looter = change.character;
        break;
    case msg::GroupChange::difficulty:
        group.dungeon_difficulty = change.dungeon_difficulty;
        group.raid_difficulty = change.raid_difficulty;
        break;
    case msg::GroupChange::renamed:
        for (auto& member : group.members)
            if (member.character == change.character)
                member.name = change.name;
        break;
    case msg::GroupChange::disbanded:
        drop_group(group.id); // `group` is gone now
        if (m_on_group)
            m_on_group(&*before, &change, nullptr);
        return true;
    }
    if (m_on_group)
        m_on_group(&*before, &change, &group);
    return true;
}

bool Mirrors::change_guild(GuildState& guild, msg::GuildChanged const& change)
{
    if (change.version != guild.version + 1)
    {
        ++m_counters.gaps;
        want_guild(guild.id);
        return false;
    }
    ++m_counters.changes;
    std::optional<GuildState> before;
    if (m_on_guild)
        before = guild;
    guild.version = change.version;
    auto const point = [this, id = guild.id](Guid guid, std::uint32_t to) {
        auto const it = m_characters.find(guid);
        if (it == m_characters.end())
            return;
        if (to != 0 || it->second.guild == id)
            it->second.guild = to;
    };
    switch (change.change)
    {
    case msg::GuildChange::joined:
    {
        guild.members[change.character] = change.rank;
        auto record = change.member;
        record.character = change.character;
        record.rank = change.rank;
        guild.records[change.character] = std::move(record);
        point(change.character, guild.id);
        break;
    }
    case msg::GuildChange::left:
        guild.members.erase(change.character);
        guild.records.erase(change.character);
        point(change.character, 0);
        break;
    case msg::GuildChange::member_rank:
        if (auto const it = guild.members.find(change.character); it != guild.members.end())
            it->second = change.rank;
        if (auto const it = guild.records.find(change.character); it != guild.records.end())
            it->second.rank = change.rank;
        break;
    case msg::GuildChange::rank_rights:
        guild.ranks[change.rank] = change.rights;
        guild.rank_names[change.rank] = change.text;
        break;
    case msg::GuildChange::rank_removed:
        guild.ranks.erase(change.rank);
        guild.rank_names.erase(change.rank);
        break;
    case msg::GuildChange::rank_bank: break; // there are no banks
    case msg::GuildChange::leader: guild.leader = change.character; break;
    case msg::GuildChange::motd: guild.motd = change.text; break;
    case msg::GuildChange::info: guild.info = change.text; break;
    case msg::GuildChange::public_note:
        if (auto const it = guild.records.find(change.character); it != guild.records.end())
            it->second.public_note = change.text;
        break;
    case msg::GuildChange::officer_note:
        if (auto const it = guild.records.find(change.character); it != guild.records.end())
            it->second.officer_note = change.text;
        break;
    case msg::GuildChange::renamed:
        if (auto const it = guild.records.find(change.character); it != guild.records.end())
            it->second.name = change.text;
        break;
    case msg::GuildChange::disbanded:
        drop_guild(guild.id); // `guild` is gone now
        if (m_on_guild)
            m_on_guild(&*before, &change, nullptr);
        return true;
    }
    if (m_on_guild)
        m_on_guild(&*before, &change, &guild);
    return true;
}

void Mirrors::replay_group(std::uint32_t id)
{
    auto pending = m_pending_groups.find(id);
    if (pending == m_pending_groups.end() || loading_group(id))
        return;
    auto waiting = std::move(pending->second);
    m_pending_groups.erase(pending);
    std::ranges::sort(waiting.changes, {}, &msg::GroupChanged::version);
    for (auto const& change : waiting.changes)
    {
        auto const held = m_groups.find(id);
        if (held == m_groups.end())
            break; // disbanded (or gone): nothing more applies
        if (change.version <= held->second.version)
        {
            ++m_counters.stale;
            continue;
        }
        if (!change_group(held->second, change))
            return; // wanted again: what follows waits for the next snapshot... and is newer than it, or not needed
    }
    if (waiting.overflow)
        want_group(id);
}

void Mirrors::replay_guild(std::uint32_t id)
{
    auto pending = m_pending_guilds.find(id);
    if (pending == m_pending_guilds.end() || loading_guild(id))
        return;
    auto waiting = std::move(pending->second);
    m_pending_guilds.erase(pending);
    std::ranges::sort(waiting.changes, {}, &msg::GuildChanged::version);
    for (auto const& change : waiting.changes)
    {
        auto const held = m_guilds.find(id);
        if (held == m_guilds.end())
            break;
        if (change.version <= held->second.version)
        {
            ++m_counters.stale;
            continue;
        }
        if (!change_guild(held->second, change))
            return;
    }
    if (waiting.overflow)
        want_guild(id);
}

// --- Objects ------------------------------------------------------------------------------------------------------

void Mirrors::want_group(std::uint32_t id)
{
    if (!m_loading_groups.contains(id))
        m_want_groups.insert(id);
}

void Mirrors::want_guild(std::uint32_t id)
{
    if (!m_loading_guilds.contains(id))
        m_want_guilds.insert(id);
}

void Mirrors::set_group(msg::GroupMirror const& snapshot)
{
    std::optional<GroupState> before;
    if (auto const held = m_groups.find(snapshot.group); held != m_groups.end() && m_on_group)
        before = held->second;
    auto& group = m_groups[snapshot.group];
    // Those it held before and no longer lists are out.
    for (auto const& member : group.members)
    {
        if (std::ranges::find(snapshot.members, member.character, &msg::GroupMember::character) ==
            snapshot.members.end())
        {
            if (auto const it = m_characters.find(member.character);
                it != m_characters.end() && it->second.group == snapshot.group)
                it->second.group = 0;
        }
    }
    group.id = snapshot.group;
    group.version = snapshot.version;
    group.raid = snapshot.raid;
    group.leader = snapshot.leader;
    group.members = snapshot.members;
    group.loot_method = snapshot.loot_method;
    group.loot_threshold = snapshot.loot_threshold;
    group.looter = snapshot.looter;
    group.dungeon_difficulty = snapshot.dungeon_difficulty;
    group.raid_difficulty = snapshot.raid_difficulty;
    for (auto const& member : group.members)
    {
        if (auto const it = m_characters.find(member.character); it != m_characters.end())
            it->second.group = snapshot.group;
    }
    if (m_on_group)
        m_on_group(before ? &*before : nullptr, nullptr, &group);
}

void Mirrors::set_guild(msg::GuildMirror const& snapshot)
{
    std::optional<GuildState> before;
    if (auto const held = m_guilds.find(snapshot.guild); held != m_guilds.end() && m_on_guild)
        before = held->second;
    auto& guild = m_guilds[snapshot.guild];
    for (auto const& [guid, rank] : guild.members)
    {
        if (std::ranges::find(snapshot.members, guid, &msg::GuildMember::character) == snapshot.members.end())
        {
            if (auto const it = m_characters.find(guid); it != m_characters.end() && it->second.guild == snapshot.guild)
                it->second.guild = 0;
        }
    }
    guild.id = snapshot.guild;
    guild.version = snapshot.version;
    guild.leader = snapshot.leader;
    guild.ranks.clear();
    for (auto const& rank : snapshot.ranks)
        guild.ranks[rank.rank] = rank.rights;
    guild.members.clear();
    guild.records.clear();
    guild.rank_names.clear();
    for (auto const& rank : snapshot.ranks)
        guild.rank_names[rank.rank] = rank.name;
    guild.name = snapshot.name;
    guild.motd = snapshot.motd;
    guild.info = snapshot.info;
    guild.created_at = snapshot.created_at;
    for (auto const& member : snapshot.members)
    {
        guild.members[member.character] = member.rank;
        guild.records[member.character] = member;
        if (auto const it = m_characters.find(member.character); it != m_characters.end())
            it->second.guild = snapshot.guild;
    }
    if (m_on_guild)
        m_on_guild(before ? &*before : nullptr, nullptr, &guild);
}

void Mirrors::drop_group(std::uint32_t id)
{
    auto const it = m_groups.find(id);
    if (it != m_groups.end())
    {
        for (auto const& member : it->second.members)
        {
            if (auto const c = m_characters.find(member.character); c != m_characters.end() && c->second.group == id)
                c->second.group = 0;
        }
        m_groups.erase(it);
    }
    m_idle_groups.erase(id);
    // A character whose profile named it (and that was not listed) waits for nothing any more.
    for (auto& [guid, character] : m_characters)
    {
        if (character.group == id && !m_groups.contains(id))
            character.group = 0;
    }
}

void Mirrors::drop_guild(std::uint32_t id)
{
    auto const it = m_guilds.find(id);
    if (it != m_guilds.end())
    {
        for (auto const& [guid, rank] : it->second.members)
        {
            if (auto const c = m_characters.find(guid); c != m_characters.end() && c->second.guild == id)
                c->second.guild = 0;
        }
        m_guilds.erase(it);
    }
    m_idle_guilds.erase(id);
    for (auto& [guid, character] : m_characters)
    {
        if (character.guild == id)
            character.guild = 0;
    }
}

void Mirrors::check_ready(std::vector<Guid>& ready)
{
    for (auto it = m_not_ready.begin(); it != m_not_ready.end();)
    {
        if (this->ready(*it))
        {
            ready.push_back(*it);
            it = m_not_ready.erase(it);
        }
        else
            ++it;
    }
}

void Mirrors::tick(Clock::time_point now)
{
    if (now - m_last_release < release_period)
        return;
    m_last_release = now;
    std::set<std::uint32_t> used_groups;
    std::set<std::uint32_t> used_guilds;
    for (auto const& [guid, character] : m_characters)
    {
        if (character.group != 0)
            used_groups.insert(character.group);
        if (character.guild != 0)
            used_guilds.insert(character.guild);
    }
    auto release = [&](auto& objects, auto& idle, auto const& used, auto&& drop) {
        std::vector<std::uint32_t> dropped;
        for (auto const& [id, object] : objects)
        {
            if (used.contains(id))
            {
                idle.erase(id);
                continue;
            }
            auto const [since, inserted] = idle.try_emplace(id, now);
            if (!inserted && now - since->second >= m_limits.keep)
                dropped.push_back(id);
        }
        for (auto const id : dropped)
        {
            ++m_counters.released;
            drop(id);
        }
    };
    release(m_groups, m_idle_groups, used_groups, [this](std::uint32_t id) { drop_group(id); });
    release(m_guilds, m_idle_guilds, used_guilds, [this](std::uint32_t id) { drop_guild(id); });
}

// --- Questions ----------------------------------------------------------------------------------------------------

bool Mirrors::ready(Guid guid) const
{
    auto const it = m_characters.find(guid);
    if (it == m_characters.end() || !it->second.loaded)
        return false;
    auto const& character = it->second;
    if (character.group != 0 && !m_groups.contains(character.group))
        return false;
    if (character.guild != 0 && !m_guilds.contains(character.guild))
        return false;
    return true;
}

GroupState const* Mirrors::group_of(Guid guid) const
{
    auto const it = m_characters.find(guid);
    return it == m_characters.end() || it->second.group == 0 ? nullptr : group(it->second.group);
}

GuildState const* Mirrors::guild_of(Guid guid) const
{
    auto const it = m_characters.find(guid);
    return it == m_characters.end() || it->second.guild == 0 ? nullptr : guild(it->second.guild);
}

GroupState const* Mirrors::group(std::uint32_t id) const
{
    auto const it = m_groups.find(id);
    return it == m_groups.end() ? nullptr : &it->second;
}

GuildState const* Mirrors::guild(std::uint32_t id) const
{
    auto const it = m_guilds.find(id);
    return it == m_guilds.end() ? nullptr : &it->second;
}

} // namespace cm::social
