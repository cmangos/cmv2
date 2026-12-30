// SPDX-License-Identifier: MIT
#include "social/core/Guilds.h"

#include "social/core/Names.h"

#include <cm/link/Text.h>

#include <algorithm>
#include <limits>
#include <set>
#include <utility>

namespace cm::social
{

namespace msg = link::msg;
namespace right = link::msg::guild_right;
using msg::GuildCode;
using msg::GuildEventKind;
using msg::GuildOp;
using msg::GuildVerb;

namespace
{

msg::GuildEvent event_of(GuildEventKind kind, std::uint32_t guild = 0)
{
    msg::GuildEvent event;
    event.kind = kind;
    event.guild = guild;
    return event;
}

std::vector<msg::GuildRank> ranks_of(GuildState const& guild)
{
    std::vector<msg::GuildRank> out;
    out.reserve(guild.ranks.size());
    for (auto const& [rank, rights] : guild.ranks)
        out.push_back(guild.rank_record(rank));
    return out;
}

// The store lets in who is brought by a member that may invite. An invitation is from the guild: whoever sent it may have left since, or
// have lost the right to; then it is the master who brings it.
Guid who_lets_in(GuildState const& guild, Guid inviter)
{
    return (guild.rights(inviter) & right::invite) != 0 ? inviter : guild.leader;
}

} // namespace

GuildCode code_of(msg::GuildResult result) noexcept
{
    switch (result)
    {
    case msg::GuildResult::ok: return GuildCode::ok;
    case msg::GuildResult::version_conflict: return GuildCode::busy;
    case msg::GuildResult::not_found:
    case msg::GuildResult::not_in_guild: return GuildCode::not_in_guild;
    case msg::GuildResult::target_not_found: return GuildCode::player_not_found;
    case msg::GuildResult::target_not_in_guild: return GuildCode::not_in_your_guild;
    case msg::GuildResult::already_in_guild: return GuildCode::already_in_guild;
    case msg::GuildResult::no_rights: return GuildCode::no_rights;
    case msg::GuildResult::rank_too_high: return GuildCode::rank_too_high;
    case msg::GuildResult::rank_too_low: return GuildCode::rank_too_low;
    case msg::GuildResult::leader_leave: return GuildCode::leader_leave;
    case msg::GuildResult::ranks_locked: return GuildCode::ranks_locked;
    case msg::GuildResult::invalid: return GuildCode::invalid;
    case msg::GuildResult::unavailable: return GuildCode::unavailable;
    }
    return GuildCode::unavailable;
}

Guilds::Guilds(RealmId realm, Distributor& distributor, Presence const& presence, RealmRules const& rules, People const& people, Mirrors const& mirrors,
    GuildLimits limits)
    : m_realm(realm), m_distributor(distributor), m_presence(presence), m_rules(rules), m_people(people), m_mirrors(mirrors), m_limits(limits),
      m_unix_now([] { return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count(); })
{
    // The store remembers a key for 10 minutes: those of a service that starts again are others.
    auto const us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    m_next_key = (static_cast<std::uint64_t>(us) << 8U) | realm;
}

// --- Who comes and goes ---

void Guilds::arrived(std::span<const Guid> guids)
{
    for (auto const guid : guids)
    {
        auto const* const player = m_presence.find(guid);
        if (player == nullptr || !m_mirrors.ready(guid))
            continue;
        auto const before = std::exchange(m_here[guid], player->route.session);
        if (before == player->route.session)
            continue;
        bool const comes = m_coming.erase(guid) != 0 || before != 0; // else it was there before us
        tell_map(guid); // that it has none, too: it may have left it meanwhile
        auto const* const guild = m_mirrors.guild_of(guid);
        if (guild == nullptr || !comes)
            continue;
        auto on = event_of(GuildEventKind::signed_on, guild->id);
        on.target = name_of(*guild, guid);
        send(on, present(*guild, guid));
        show_motd(*guild, player->route);
    }
}

void Guilds::show_motd(GuildState const& guild, msg::Route const& to)
{
    if (guild.motd.empty())
        return;
    auto motd = event_of(GuildEventKind::motd, guild.id);
    motd.text = guild.motd;
    send(motd, to);
}

void Guilds::leaving(std::span<const Guid> guids)
{
    for (auto const guid : guids)
    {
        m_invitations.erase(guid);
        m_coming.erase(guid);
        if (m_here.erase(guid) == 0)
            continue;
        auto const* const guild = m_mirrors.guild_of(guid);
        if (guild == nullptr)
            continue;
        auto off = event_of(GuildEventKind::signed_off, guild->id);
        off.target = name_of(*guild, guid);
        send(off, present(*guild, guid));
    }
}

void Guilds::tell_map(Guid guid) const
{
    auto const* const player = m_presence.find(guid);
    if (!m_map || player == nullptr || !m_mirrors.ready(guid))
        return;
    auto const* const guild = m_mirrors.guild_of(guid);
    auto const member = guild != nullptr ? guild->members.find(guid) : decltype(guild->members.find(guid)){};
    bool const in = guild != nullptr && member != guild->members.end();
    m_map(*player, in ? guild->id : 0, in ? member->second : std::uint8_t{0});
}

void Guilds::tell_map(std::span<const Guid> guids) const
{
    for (auto const guid : guids)
        tell_map(guid);
}

void Guilds::tick(Clock::time_point now)
{
    std::erase_if(m_invitations, [now](auto const& item) { return item.second.until <= now; });
}

std::string Guilds::name_for(Guid guid) const
{
    auto const* const guild = m_mirrors.guild_of(guid);
    return guild != nullptr ? guild->name : std::string{};
}

// --- What is sent ---

void Guilds::send(msg::GuildEvent const& event, std::span<const msg::Route> to)
{
    if (!to.empty())
        m_distributor.deliver(Level::group, event, to);
}

void Guilds::result(msg::Route const& to, GuildVerb verb, GuildCode code, std::string_view name)
{
    if (code != GuildCode::ok)
        ++m_counters.refused;
    auto event = event_of(GuildEventKind::result);
    event.verb = verb;
    event.code = code;
    event.name = link::sanitize_text(name, msg::max_guild_name_bytes);
    send(event, to);
}

void Guilds::unavailable(msg::Route const& to, GuildVerb verb)
{
    result(to, verb, GuildCode::unavailable);
}

Guilds::Routes Guilds::present(GuildState const& guild, Guid except) const
{
    Routes routes;
    for (auto const& [guid, rank] : guild.members)
        if (auto const* const player = guid != except ? m_presence.find(guid) : nullptr)
            routes.push_back(player->route);
    return routes;
}

msg::GuildName Guilds::name_of(GuildState const& guild, Guid guid) const
{
    if (auto const* const player = m_presence.find(guid))
        return {guid, player->facts.name};
    auto const record = guild.records.find(guid);
    return {guid, record != guild.records.end() ? record->second.name : std::string{}};
}

Guid Guilds::member_named(GuildState const& guild, std::string_view name)
{
    auto const key = name_key(name);
    auto const at = std::ranges::find_if(guild.records, [&](auto const& one) { return name_key(one.second.name) == key; });
    return at != guild.records.end() ? at->first : 0;
}

// --- What a player asks ---

void Guilds::command(Player const& asker, msg::GuildCommand const& command, Clock::time_point now)
{
    auto const* const guild = m_mirrors.guild_of(asker.guid);
    switch (command.verb)
    {
    case GuildVerb::accept: return accept(asker, now);
    case GuildVerb::decline: return decline(asker);
    case GuildVerb::query: return query(asker, command.guild, command.guild != 0 ? m_mirrors.guild(command.guild) : guild);
    default: break;
    }
    if (guild == nullptr || !guild->members.contains(asker.guid))
        return result(asker.route, command.verb, GuildCode::not_in_guild);
    switch (command.verb)
    {
    case GuildVerb::roster: return roster(asker, *guild);
    case GuildVerb::info: return info(asker, *guild);
    case GuildVerb::permissions: return permissions(asker, *guild);
    case GuildVerb::event_log: return event_log(asker, *guild);
    case GuildVerb::invite: return invite(asker, *guild, command, now);
    case GuildVerb::leave:
        if (asker.guid == guild->leader && guild->members.size() > 1)
            return result(asker.route, command.verb, GuildCode::leader_leave);
        return edit(asker.route, command.verb, request(*guild, GuildOp::leave, asker.guid), guild->name);
    case GuildVerb::remove:
    case GuildVerb::promote:
    case GuildVerb::demote:
    case GuildVerb::set_leader: return about_a_member(asker, *guild, command);
    case GuildVerb::motd:
    case GuildVerb::info_text:
    case GuildVerb::public_note:
    case GuildVerb::officer_note: return write_text(asker, *guild, command);
    default: return as_master(asker, *guild, command);
    }
}

void Guilds::about_a_member(Player const& asker, GuildState const& guild, msg::GuildCommand const& command)
{
    auto const target = member_named(guild, command.target);
    if (target == 0)
        return result(asker.route, command.verb, GuildCode::not_in_your_guild, normalise_name(command.target));
    auto const refuse = [&](GuildCode code, std::string_view name = {}) { result(asker.route, command.verb, code, name); };
    if (target == asker.guid)
        return refuse(GuildCode::invalid);
    auto const rights = guild.rights(asker.guid);
    auto const its_rank = guild.members.at(target);
    unsigned const own_rank = guild.members.at(asker.guid);
    auto const& name = guild.records.at(target).name;
    auto op = GuildOp::set_leader;
    switch (command.verb)
    {
    case GuildVerb::remove:
        if ((rights & right::remove) == 0)
            return refuse(GuildCode::no_rights);
        if (own_rank >= its_rank)
            return refuse(GuildCode::rank_too_high, name);
        op = GuildOp::remove;
        break;
    case GuildVerb::promote:
        if ((rights & right::promote) == 0)
            return refuse(GuildCode::no_rights);
        if (own_rank + 1 >= its_rank)
            return refuse(GuildCode::rank_too_high, name);
        op = GuildOp::promote;
        break;
    case GuildVerb::demote:
        if ((rights & right::demote) == 0)
            return refuse(GuildCode::no_rights);
        if (own_rank >= its_rank)
            return refuse(GuildCode::rank_too_high, name);
        if (its_rank >= guild.lowest_rank())
            return refuse(GuildCode::rank_too_low, name);
        op = GuildOp::demote;
        break;
    default:
        if (asker.guid != guild.leader)
            return refuse(GuildCode::no_rights);
    }
    auto wanted = request(guild, op, asker.guid);
    wanted.target = target;
    edit(asker.route, command.verb, std::move(wanted), name);
}

void Guilds::write_text(Player const& asker, GuildState const& guild, msg::GuildCommand const& command)
{
    struct Text
    {
        std::uint32_t right = 0;
        GuildOp op = GuildOp::motd;
        bool of_a_member = false;
    };
    auto const what = command.verb == GuildVerb::motd          ? Text{right::set_motd, GuildOp::motd, false}
                      : command.verb == GuildVerb::info_text   ? Text{right::edit_info, GuildOp::info, false}
                      : command.verb == GuildVerb::public_note ? Text{right::edit_public_note, GuildOp::public_note, true}
                                                               : Text{right::edit_officer_note, GuildOp::officer_note, true};
    if ((guild.rights(asker.guid) & what.right) == 0)
        return result(asker.route, command.verb, GuildCode::no_rights);
    auto wanted = request(guild, what.op, asker.guid);
    wanted.text = command.text;
    if (what.of_a_member)
    {
        wanted.target = member_named(guild, command.target);
        if (wanted.target == 0)
            return result(asker.route, command.verb, GuildCode::not_in_your_guild, normalise_name(command.target));
    }
    edit(asker.route, command.verb, std::move(wanted), {});
}

void Guilds::as_master(Player const& asker, GuildState const& guild, msg::GuildCommand const& command)
{
    if (asker.guid != guild.leader)
        return result(asker.route, command.verb, GuildCode::no_rights);
    auto op = GuildOp::disband;
    switch (command.verb)
    {
    case GuildVerb::rank_add: op = GuildOp::rank_add; break;
    case GuildVerb::rank_edit: op = GuildOp::rank_edit; break;
    case GuildVerb::rank_delete: op = GuildOp::rank_delete; break;
    case GuildVerb::disband: break;
    default: return result(asker.route, command.verb, GuildCode::invalid); // there are no banks
    }
    auto wanted = request(guild, op, asker.guid);
    wanted.rank = command.rank;
    wanted.rights = command.rights & right::all;
    wanted.text = command.text;
    edit(asker.route, command.verb, std::move(wanted), guild.name);
}

void Guilds::invite(Player const& asker, GuildState const& guild, msg::GuildCommand const& command, Clock::time_point now)
{
    if ((guild.rights(asker.guid) & right::invite) == 0)
        return result(asker.route, command.verb, GuildCode::no_rights);
    auto const* const target = m_presence.find_name(command.target);
    if (target == nullptr)
        return result(asker.route, command.verb, GuildCode::player_not_found, normalise_name(command.target));
    auto const& name = target->facts.name;
    auto const refuse = [&](GuildCode code) { result(asker.route, command.verb, code, name); };
    if (target->facts.faction != asker.facts.faction && !m_rules.share(Together::guild))
        return refuse(GuildCode::not_allied);
    if (m_people.ignores(target->guid, asker))
        return refuse(GuildCode::ignoring_you);
    if (!m_mirrors.ready(target->guid))
        return refuse(GuildCode::unavailable);
    if (m_mirrors.guild_of(target->guid) != nullptr)
        return refuse(GuildCode::already_in_guild);
    if (auto const it = m_invitations.find(target->guid); it != m_invitations.end() && it->second.until > now)
        return refuse(GuildCode::already_invited);
    m_invitations[target->guid] = {guild.id, asker.guid, now + m_limits.invite_time};
    auto invited = event_of(GuildEventKind::invited, guild.id);
    invited.name = guild.name;
    invited.actor = {asker.guid, asker.facts.name};
    send(invited, target->route);
    result(asker.route, command.verb, GuildCode::ok, name);
}

void Guilds::accept(Player const& asker, Clock::time_point now)
{
    auto const it = m_invitations.find(asker.guid);
    auto const* const guild = it != m_invitations.end() && it->second.until > now ? m_mirrors.guild(it->second.guild) : nullptr;
    if (guild == nullptr)
    {
        if (it != m_invitations.end())
            m_invitations.erase(it);
        return result(asker.route, GuildVerb::accept, GuildCode::no_invitation);
    }
    auto const invitation = it->second;
    // Over, whatever comes of it: its client asks once, and it may then be invited again.
    m_invitations.erase(it);
    auto wanted = request(*guild, GuildOp::join, who_lets_in(*guild, invitation.inviter));
    wanted.target = asker.guid;
    edit(asker.route, GuildVerb::accept, std::move(wanted), guild->name);
}

void Guilds::decline(Player const& asker)
{
    auto const it = m_invitations.find(asker.guid);
    if (it == m_invitations.end())
        return result(asker.route, GuildVerb::decline, GuildCode::no_invitation);
    auto const* const inviter = m_presence.find(it->second.inviter);
    m_invitations.erase(it);
    if (inviter == nullptr)
        return;
    auto declined = event_of(GuildEventKind::declined);
    declined.target = {asker.guid, asker.facts.name};
    send(declined, inviter->route);
}

msg::GuildEdit Guilds::request(GuildState const& guild, GuildOp op, Guid actor) const
{
    msg::GuildEdit out;
    out.realm = m_realm;
    out.guild = guild.id;
    out.version = guild.version;
    out.op = op;
    out.actor = actor;
    return out;
}

void Guilds::edit(msg::Route const& to, GuildVerb verb, msg::GuildEdit request, std::string name, int tries)
{
    request.key = m_next_key; // another each time: the store answers a key once
    m_next_key += 256; // the low bits are the realm's
    ++m_counters.edits;
    auto done = [this, to, verb, request, name = std::move(name), tries](std::optional<msg::GuildEditResult> const& reply) {
        auto code = reply ? code_of(reply->result) : GuildCode::unavailable;
        if (code == GuildCode::ok)
            ++m_counters.applied;
        if (code == GuildCode::busy)
        {
            ++m_counters.busy;
            if (tries > 1 && reply->version != 0)
            {
                auto again = request;
                again.version = reply->version;
                if (auto const* const guild = verb == GuildVerb::accept ? m_mirrors.guild(request.guild) : nullptr)
                    again.actor = who_lets_in(*guild, request.actor); // the change may be about it
                return edit(to, verb, std::move(again), name, tries - 1);
            }
        }
        // About the guild or who invites, and it is who comes in that reads it.
        if (verb == GuildVerb::accept && (code == GuildCode::busy || code == GuildCode::no_rights || code == GuildCode::not_in_guild))
            code = GuildCode::no_invitation;
        result(to, verb, code, name);
    };
    if (!m_store || !m_store(request, done))
        done(std::nullopt);
}

// --- What a guild is ---

void Guilds::roster(Player const& asker, GuildState const& guild)
{
    auto event = event_of(GuildEventKind::roster, guild.id);
    event.name = guild.name;
    event.text = guild.motd;
    event.info = guild.info;
    event.ranks = ranks_of(guild);
    bool const officer = (guild.rights(asker.guid) & right::view_officer_note) != 0;
    auto const now = m_unix_now();
    for (auto const& [guid, record] : guild.records)
    {
        auto& entry = event.roster.emplace_back();
        entry.character = guid;
        entry.name = record.name;
        entry.rank = record.rank;
        entry.level = record.level;
        entry.class_id = record.class_id;
        entry.gender = record.gender;
        entry.zone = record.zone;
        entry.public_note = record.public_note;
        if (officer)
            entry.officer_note = record.officer_note;
        if (auto const* const player = m_presence.find(guid))
        {
            entry.online = true;
            entry.afk = player->facts.afk;
            entry.dnd = player->facts.dnd;
            entry.level = player->facts.level;
            entry.zone = player->facts.zone;
        }
        else if (record.logout_at > 0 && now > record.logout_at)
            entry.offline_s = static_cast<std::uint32_t>(std::min<std::int64_t>(now - record.logout_at, std::numeric_limits<std::uint32_t>::max()));
    }
    send(event, asker.route);
}

void Guilds::info(Player const& asker, GuildState const& guild)
{
    auto event = event_of(GuildEventKind::info, guild.id);
    event.name = guild.name;
    event.text = guild.info;
    event.created_at = guild.created_at;
    event.count = static_cast<std::uint32_t>(guild.members.size());
    send(event, asker.route);
}

// Of any player its client sees. No such guild: said so, without a name, for it waits. Not while it may still be loaded: the relay asks again.
void Guilds::query(Player const& asker, std::uint32_t id, GuildState const* guild)
{
    if (guild == nullptr && !m_mirrors.settled())
        return;
    auto event = event_of(GuildEventKind::query, guild != nullptr ? guild->id : id);
    if (guild != nullptr)
    {
        event.name = guild->name;
        event.ranks = ranks_of(*guild);
    }
    send(event, asker.route);
}

void Guilds::permissions(Player const& asker, GuildState const& guild)
{
    auto event = event_of(GuildEventKind::permissions, guild.id);
    event.rank = guild.members.at(asker.guid);
    event.ranks = {guild.rank_record(event.rank)};
    send(event, asker.route);
}

void Guilds::event_log(Player const& asker, GuildState const& guild)
{
    auto done = [this, to = asker.route, id = guild.id](std::optional<msg::GuildLog> const& log) {
        auto const* const held = m_mirrors.guild(id);
        if (!log || !log->found || held == nullptr)
            return result(to, GuildVerb::event_log, log ? GuildCode::not_in_guild : GuildCode::unavailable);
        auto event = event_of(GuildEventKind::event_log, id);
        event.log = log->entries;
        std::set<Guid> cited;
        for (auto const& entry : event.log)
            cited.insert({entry.actor, entry.target});
        for (auto const who : cited)
            if (auto name = name_of(*held, who); !name.name.empty())
                event.names.push_back(std::move(name));
        send(event, to);
    };
    if (!m_log || !m_log({.realm = m_realm, .guild = guild.id}, done))
        done(std::nullopt);
}

// --- What changed ---

void Guilds::changed(GuildState const* before, msg::GuildChanged const* change, GuildState const* after)
{
    if (after == nullptr)
    {
        if (before == nullptr)
            return;
        for (auto const& [guid, rank] : before->members)
            tell_map(guid);
        auto gone = event_of(GuildEventKind::disbanded, before->id);
        gone.name = before->name;
        return send(gone, present(*before));
    }
    if (before == nullptr)
    {
        // Loaded. Those who come are told of it when they are ready; one who was there already has just joined it.
        for (auto const& [guid, rank] : after->members)
            if (m_here.contains(guid))
                tell_map(guid);
        return;
    }
    auto event = event_of(GuildEventKind::ranks_changed, after->id);
    event.count = static_cast<std::uint32_t>(after->ranks.size());
    if (change == nullptr) // some changes were missed: all may be new
    {
        for (auto const& [guid, rank] : before->members)
            tell_map(guid);
        for (auto const& [guid, rank] : after->members)
            if (!before->members.contains(guid))
                tell_map(guid);
        event.ranks = ranks_of(*after);
        return send(event, present(*after));
    }
    switch (change->change)
    {
    case msg::GuildChange::joined:
        tell_map(change->character);
        if (auto const* const player = m_presence.find(change->character)) // first
            show_motd(*after, player->route);
        event.kind = GuildEventKind::joined;
        event.target = name_of(*after, change->character);
        break;
    case msg::GuildChange::left:
    {
        tell_map(change->character);
        bool const removed = change->actor != 0 && change->actor != change->character;
        event.kind = removed ? GuildEventKind::removed : GuildEventKind::left;
        event.target = name_of(*before, change->character);
        if (removed)
            event.actor = name_of(*before, change->actor);
        auto routes = present(*after); // and the one who is out
        if (auto const* const gone = m_presence.find(change->character))
            routes.push_back(gone->route);
        return send(event, routes);
    }
    case msg::GuildChange::member_rank:
    {
        tell_map(change->character);
        auto const at = before->members.find(change->character);
        auto const old = at != before->members.end() ? at->second : change->rank;
        // Those of the old and the new master change with it: that it changed says all.
        if (change->rank == 0 || old == 0 || old == change->rank)
            return;
        event.kind = change->rank < old ? GuildEventKind::promoted : GuildEventKind::demoted;
        event.actor = name_of(*after, change->actor);
        event.target = name_of(*after, change->character);
        event.rank = change->rank;
        event.name = after->rank_record(change->rank).name;
        break;
    }
    case msg::GuildChange::leader:
        event.kind = GuildEventKind::leader_changed;
        event.actor = name_of(*after, before->leader);
        event.target = name_of(*after, change->character);
        break;
    case msg::GuildChange::motd:
        event.kind = GuildEventKind::motd;
        event.text = change->text;
        break;
    case msg::GuildChange::rank_rights:
    case msg::GuildChange::rank_removed: event.ranks = ranks_of(*after); break;
    // In the roster alone.
    case msg::GuildChange::info:
    case msg::GuildChange::public_note:
    case msg::GuildChange::officer_note:
    case msg::GuildChange::renamed: break;
    case msg::GuildChange::rank_bank:
    case msg::GuildChange::disbanded: return;
    }
    send(event, present(*after));
}

} // namespace cm::social
