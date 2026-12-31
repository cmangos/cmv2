// SPDX-License-Identifier: MIT
#include "social/core/Groups.h"

#include "social/core/Names.h"

#include <algorithm>
#include <utility>

namespace cm::social
{

namespace msg = link::msg;
namespace bits = link::msg::group_member;
namespace stat = link::msg::member_stat;
using msg::GroupCode;
using msg::GroupEventKind;
using msg::GroupOp;
using msg::GroupVerb;

namespace
{

constexpr std::chrono::milliseconds ask_again{5'000}; // the store, for another leader

msg::GroupEvent event_of(GroupEventKind kind)
{
    msg::GroupEvent event;
    event.kind = kind;
    return event;
}

msg::GroupEvent result_event(GroupVerb verb, GroupCode code)
{
    auto event = event_of(GroupEventKind::result);
    event.verb = verb;
    event.code = code;
    return event;
}

bool is_officer(GroupState const& group, Guid guid)
{
    if (guid == group.leader)
        return true;
    auto const* const member = group.member(guid);
    return group.raid && member != nullptr && (member->flags & bits::assistant) != 0;
}

std::size_t in_subgroup(GroupState const& group, std::uint8_t subgroup)
{
    return static_cast<std::size_t>(std::ranges::count(group.members, subgroup, &msg::GroupMember::subgroup));
}

} // namespace

GroupCode code_of(msg::GroupResult result) noexcept
{
    switch (result)
    {
    case msg::GroupResult::ok: return GroupCode::ok;
    case msg::GroupResult::version_conflict: return GroupCode::busy;
    case msg::GroupResult::not_found:
    case msg::GroupResult::not_in_group: return GroupCode::not_in_group;
    case msg::GroupResult::target_not_found: return GroupCode::player_not_found;
    case msg::GroupResult::target_not_in_group: return GroupCode::target_not_in_group;
    case msg::GroupResult::already_in_group: return GroupCode::already_in_group;
    case msg::GroupResult::not_leader: return GroupCode::not_leader;
    case msg::GroupResult::full: return GroupCode::full;
    case msg::GroupResult::subgroup_full: return GroupCode::subgroup_full;
    case msg::GroupResult::not_raid: return GroupCode::not_raid;
    case msg::GroupResult::invalid: return GroupCode::invalid;
    case msg::GroupResult::unavailable: return GroupCode::unavailable;
    }
    return GroupCode::unavailable;
}

void merge(msg::MemberStats& state, msg::MemberStats const& update)
{
    auto const has = [&](std::uint32_t bit) { return (update.mask & bit) != 0; };
    if (has(stat::status))
        state.status = update.status;
    if (has(stat::health))
        state.health = update.health;
    if (has(stat::max_health))
        state.max_health = update.max_health;
    if (has(stat::power_type))
        state.power_type = update.power_type;
    if (has(stat::power))
        state.power = update.power;
    if (has(stat::max_power))
        state.max_power = update.max_power;
    if (has(stat::level))
        state.level = update.level;
    if (has(stat::zone))
        state.zone = update.zone;
    if (has(stat::position))
    {
        state.x = update.x;
        state.y = update.y;
    }
    if (has(stat::auras))
        state.auras = update.auras;
    if (has(stat::pet_guid))
        state.pet_guid = update.pet_guid;
    if (has(stat::pet_name))
        state.pet_name = update.pet_name;
    if (has(stat::pet_display))
        state.pet_display = update.pet_display;
    if (has(stat::pet_health))
        state.pet_health = update.pet_health;
    if (has(stat::pet_max_health))
        state.pet_max_health = update.pet_max_health;
    if (has(stat::pet_power_type))
        state.pet_power_type = update.pet_power_type;
    if (has(stat::pet_power))
        state.pet_power = update.pet_power;
    if (has(stat::pet_max_power))
        state.pet_max_power = update.pet_max_power;
    if (has(stat::pet_auras))
        state.pet_auras = update.pet_auras;
    state.mask |= update.mask;
}

Groups::Groups(RealmId realm, Distributor& distributor, Accounts const& accounts, Presence const& presence, RealmRules const& rules, People const& people, Mirrors const& mirrors,
    GroupLimits limits, std::uint32_t seed)
    : m_realm(realm), m_distributor(distributor), m_accounts(accounts), m_presence(presence), m_rules(rules), m_people(people), m_mirrors(mirrors), m_limits(limits), m_random(seed)
{
    // The store remembers a key for 10 minutes: those of a service that starts again are others.
    auto const us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    m_next_key = (static_cast<std::uint64_t>(us) << 8U) | realm;
}

// --- Who comes and goes ---

void Groups::arrived(std::span<const Guid> guids, Clock::time_point now)
{
    for (auto const guid : guids)
    {
        auto const* const player = m_presence.find(guid);
        if (player == nullptr || !m_mirrors.ready(guid) || std::exchange(m_here[guid], player->route.session) == player->route.session)
            continue;
        m_quitting.erase(guid);
        m_on_map.erase(guid); // it has just come into its map
        tell_map(guid);
        auto const* const group = m_mirrors.group_of(guid);
        if (group == nullptr)
            continue;
        if (guid == group->leader)
            m_leader_away.erase(group->id);
        else if (m_presence.find(group->leader) == nullptr)
            // Nobody of it played: they may all be on their way back, and the leader too, as after the fall of a map.
            m_leader_away.try_emplace(group->id, now + leader_wait(true));
        send_list(*group);
    }
}

void Groups::leaving(std::span<const Guid> guids, std::span<const Guid> quit, Clock::time_point now)
{
    for (auto const guid : guids)
    {
        m_invitations.erase(guid);
        m_stats.erase(guid);
        m_on_map.erase(guid);
        if (m_here.erase(guid) == 0)
            continue;
        auto const* const group = m_mirrors.group_of(guid);
        if (group == nullptr)
            continue;
        // The store takes it out with its last write, and says so in a moment: not offline first.
        if (!group->raid && m_rules.who_quits_leaves_its_party() && std::ranges::contains(quit, guid))
            m_quitting[guid] = {group->id, now + m_limits.quitting};
        else
            gone_offline(*group, guid, now);
    }
}

void Groups::gone_offline(GroupState const& group, Guid guid, Clock::time_point now)
{
    if (present(group).empty())
        m_leader_away.erase(group.id); // from the first who comes back on, then
    else if (guid == group.leader)
        m_leader_away.try_emplace(group.id, now + leader_wait(group.raid));
    if (auto const check = m_checks.find(group.id); check != m_checks.end() && check->second.answered.insert(guid).second)
    {
        auto answer = event_of(GroupEventKind::ready_check_answer);
        answer.target = {guid, group.member(guid) != nullptr ? group.member(guid)->name : std::string{}};
        send(answer, answer_routes(group));
        end_check_when_all_answered(group);
    }
    send_list(group);
}

void Groups::tell_map(std::span<const Guid> guids)
{
    for (auto const guid : guids)
    {
        m_on_map.erase(guid);
        tell_map(guid);
    }
}

void Groups::tell_map(Guid guid)
{
    auto const* const player = m_presence.find(guid);
    if (!m_map || player == nullptr || !m_mirrors.ready(guid))
        return;
    auto const* const group = m_mirrors.group_of(guid);
    OnMap now;
    if (group != nullptr)
    {
        auto const* const member = group->member(guid);
        now = {.group = group->id, .subgroup = member != nullptr ? member->subgroup : std::uint8_t{0}, .leads = group->leader == guid};
    }
    auto const known = m_on_map.find(guid);
    if (now == (known == m_on_map.end() ? OnMap{} : known->second))
        return;
    m_on_map[guid] = now;
    m_map(*player, now);
}

void Groups::tick(Clock::time_point now)
{
    m_now = now;
    std::erase_if(m_invitations, [now](auto const& item) { return item.second.until <= now; });
    for (auto it = m_checks.begin(); it != m_checks.end();)
        if (it->second.until > now)
            ++it;
        else
        {
            finish_check(it->first, it->second);
            it = m_checks.erase(it);
        }
    std::vector<std::pair<Guid, GroupId>> still; // the store is away, or slow
    std::erase_if(m_quitting, [&](auto const& item) {
        if (item.second.until <= now)
            still.emplace_back(item.first, item.second.group);
        return item.second.until <= now;
    });
    for (auto const& [guid, id] : still)
        if (auto const* const group = m_mirrors.group(id); group != nullptr && group->member(guid) != nullptr && m_presence.find(guid) == nullptr)
            gone_offline(*group, guid, now);
    for (auto it = m_leader_away.begin(); it != m_leader_away.end();)
    {
        auto const* const group = m_mirrors.group(it->first);
        auto const next = group != nullptr && m_presence.find(group->leader) == nullptr ? successor(*group, group->leader) : 0;
        if (next == 0) // it is back, or nobody plays
        {
            it = m_leader_away.erase(it);
            continue;
        }
        if (it->second <= now)
        {
            msg::GroupEdit request;
            request.group = group->id;
            request.version = group->version;
            request.op = GroupOp::set_leader;
            request.target = next;
            ++m_counters.leader_handovers;
            edit(nullptr, GroupVerb::set_leader, request);
            it->second = now + ask_again; // if nothing comes of it
        }
        ++it;
    }
}

// --- What is sent ---

void Groups::send(msg::GroupEvent const& event, std::span<const msg::Route> to)
{
    if (!to.empty())
        m_distributor.deliver(Level::group, event, to);
}

void Groups::result(Player const& asker, GroupVerb verb, GroupCode code, std::string name)
{
    if (code != GroupCode::ok)
        ++m_counters.refused;
    auto event = result_event(verb, code);
    event.name = std::move(name);
    send(event, asker.route);
}

void Groups::unavailable(msg::Route const& to, GroupVerb verb)
{
    ++m_counters.refused;
    send(result_event(verb, GroupCode::unavailable), to);
}

Groups::Routes Groups::present(GroupState const& group, Guid except) const
{
    Routes routes;
    for (auto const& member : group.members)
        if (auto const* const player = member.character != except ? m_presence.find(member.character) : nullptr)
            routes.push_back(player->route);
    return routes;
}

msg::GroupName Groups::name_of(Guid guid) const
{
    if (auto const* const player = m_presence.find(guid))
        return {guid, player->facts.name};
    if (auto const* const group = m_mirrors.group_of(guid))
        if (auto const* const member = group->member(guid))
            return {guid, member->name};
    return {guid, {}};
}

msg::GroupView Groups::view(GroupState const& group) const
{
    msg::GroupView out;
    out.group = group.id;
    out.raid = group.raid;
    out.leader = group.leader;
    out.loot_method = group.loot_method;
    out.loot_threshold = group.loot_threshold;
    out.looter = group.looter;
    out.dungeon_difficulty = group.dungeon_difficulty;
    out.raid_difficulty = group.raid_difficulty;
    for (auto const& member : group.members)
        out.members.push_back({member.character, member.name, m_presence.find(member.character) != nullptr, member.subgroup, member.flags});
    if (m_complete)
        m_complete(out);
    return out;
}

Groups::Routes Groups::answer_routes(GroupState const& group) const
{
    Routes routes;
    bool const assistants = msg::ready_answers_to_assistants(m_rules.expansion);
    for (auto const& member : group.members)
        if (member.character == group.leader || (assistants && (member.flags & bits::assistant) != 0))
            if (auto const* const player = m_presence.find(member.character))
                routes.push_back(player->route);
    return routes;
}

void Groups::send_list(GroupState const& group)
{
    auto list = event_of(GroupEventKind::list);
    list.group = view(group);
    send(list, present(group));
}

Guid Groups::successor(GroupState const& group, Guid leaving) const
{
    Guid first = 0;
    for (auto const& member : group.members)
    {
        if (member.character == leaving || m_presence.find(member.character) == nullptr)
            continue;
        if (!group.raid || (member.flags & bits::assistant) != 0)
            return member.character;
        if (first == 0)
            first = member.character;
    }
    return first;
}

Guid Groups::target_of(GroupState const& group, msg::GroupCommand const& command)
{
    if (command.guid != 0)
        return group.member(command.guid) != nullptr ? command.guid : 0;
    auto const key = name_key(command.target);
    auto const it = std::ranges::find_if(group.members, [&](msg::GroupMember const& member) { return name_key(member.name) == key; });
    return it != group.members.end() ? it->character : 0;
}

// --- What a player asks ---

void Groups::command(Player const& asker, msg::GroupCommand const& command, Clock::time_point now)
{
    auto const* const group = m_mirrors.group_of(asker.guid);
    switch (command.verb)
    {
    case GroupVerb::invite: return invite(asker, group, command, now);
    case GroupVerb::accept: return accept(asker, now);
    case GroupVerb::decline: return decline(asker);
    case GroupVerb::member_stats: return member_stats(asker, group, command.guid);
    case GroupVerb::roll: return roll(asker, group, command);
    case GroupVerb::list:
    {
        auto list = event_of(GroupEventKind::list);
        if (group != nullptr)
            list.group = view(*group);
        return send(list, asker.route);
    }
    default: break;
    }
    if (group == nullptr)
        return result(asker, command.verb, GroupCode::not_in_group);
    switch (command.verb)
    {
    case GroupVerb::ping: return ping(asker, *group, command);
    case GroupVerb::raid_icon: return raid_icon(asker, *group, command);
    case GroupVerb::ready_check: return start_check(asker, *group, now);
    case GroupVerb::ready_check_answer: return answer_check(asker, *group, command.on);
    case GroupVerb::uninvite:
        if (m_vote_on && command.guid != 0 && m_vote_on(asker, *group, command.guid, command.target))
            return;
        [[fallthrough]];
    default: return manage(asker, *group, command);
    }
}

void Groups::invite(Player const& asker, GroupState const* group, msg::GroupCommand const& command, Clock::time_point now)
{
    if (group != nullptr)
    {
        if (!is_officer(*group, asker.guid))
            return result(asker, command.verb, GroupCode::not_leader);
        if (group->members.size() >= (group->raid ? msg::raid_size : msg::party_size))
            return result(asker, command.verb, GroupCode::full);
    }
    auto const* const target = m_presence.find_name(command.target);
    if (target == nullptr)
        return result(asker, command.verb, GroupCode::player_not_found, normalise_name(command.target));
    auto const& name = target->facts.name;
    if (target->guid == asker.guid)
        return result(asker, command.verb, GroupCode::invalid, name);
    if (target->facts.faction != asker.facts.faction && !m_rules.share(Together::group) && m_accounts.get(asker.account).security == 0)
        return result(asker, command.verb, GroupCode::not_allied, name);
    if (m_people.ignores(target->guid, asker))
        return result(asker, command.verb, GroupCode::ignoring_you, name);
    if (group != nullptr && group->raid && target->facts.level < m_rules.raid_level() && !target->facts.low_level_raids)
        return result(asker, command.verb, GroupCode::raid_level, name);
    if (!m_mirrors.ready(target->guid))
        return result(asker, command.verb, GroupCode::unavailable, name);
    auto invited = event_of(GroupEventKind::invited);
    invited.actor = {asker.guid, asker.facts.name};
    if (m_mirrors.group_of(target->guid) != nullptr)
    {
        if (m_rules.tells_who_has_a_group())
        {
            invited.code = GroupCode::already_in_group;
            send(invited, target->route);
        }
        return result(asker, command.verb, GroupCode::already_in_group, name);
    }
    if (auto const it = m_invitations.find(target->guid); it != m_invitations.end() && it->second.until > now)
        return result(asker, command.verb, GroupCode::already_invited, name);
    m_invitations[target->guid] = {asker.guid, group != nullptr ? group->id : 0, now + m_limits.invite_time};
    if (group != nullptr)
        invited.group = view(*group);
    send(invited, target->route);
    result(asker, command.verb, GroupCode::ok, name);
}

void Groups::accept(Player const& asker, Clock::time_point now)
{
    auto const it = m_invitations.find(asker.guid);
    if (it == m_invitations.end() || it->second.until <= now)
        return result(asker, GroupVerb::accept, GroupCode::no_invitation);
    auto const invitation = it->second;
    m_invitations.erase(it);
    msg::GroupEdit request;
    request.target = asker.guid;
    if (invitation.group != 0)
    {
        // To that group, even if who invited is in it no more, or invites nobody now: it could when it did.
        if (m_mirrors.group(invitation.group) == nullptr)
            return result(asker, GroupVerb::accept, GroupCode::no_invitation);
        request.op = GroupOp::join;
        request.group = invitation.group;
    }
    else
    {
        // To one that is not made yet. Who invited left the world, or went into another's group: there will be none.
        if (m_presence.find(invitation.inviter) == nullptr || m_mirrors.group_of(invitation.inviter) != nullptr)
            return result(asker, GroupVerb::accept, GroupCode::no_invitation);
        request.op = GroupOp::create;
        request.actor = invitation.inviter;
    }
    edit(&asker, GroupVerb::accept, request);
}

void Groups::decline(Player const& asker)
{
    auto const it = m_invitations.find(asker.guid);
    if (it == m_invitations.end())
        return result(asker, GroupVerb::decline, GroupCode::no_invitation);
    auto const* const inviter = m_presence.find(it->second.inviter);
    m_invitations.erase(it);
    if (inviter == nullptr)
        return;
    auto declined = event_of(GroupEventKind::declined);
    declined.target = {asker.guid, asker.facts.name};
    send(declined, inviter->route);
}

void Groups::manage(Player const& asker, GroupState const& group, msg::GroupCommand const& command)
{
    bool const leads = asker.guid == group.leader;
    msg::GroupEdit request;
    request.group = group.id;
    request.version = group.version;
    request.actor = asker.guid;
    auto const target = target_of(group, command);
    auto const name = target != 0 ? group.member(target)->name : command.guid != 0 ? name_of(command.guid).name : normalise_name(command.target);
    auto const refuse = [&](GroupCode code) { result(asker, command.verb, code, name); };

    switch (command.verb)
    {
    case GroupVerb::leave:
        request.op = GroupOp::leave;
        request.version = 0;
        if (leads)
            request.target = successor(group, asker.guid);
        return edit(&asker, command.verb, request);
    case GroupVerb::uninvite:
    case GroupVerb::set_leader:
        if (command.verb == GroupVerb::uninvite ? !is_officer(group, asker.guid) : !leads)
            return refuse(GroupCode::not_leader);
        if (target == 0)
            return refuse(GroupCode::target_not_in_group);
        if (target == asker.guid)
            return refuse(GroupCode::invalid);
        if (target == group.leader)
            return refuse(GroupCode::not_leader);
        request.op = command.verb == GroupVerb::uninvite ? GroupOp::remove : GroupOp::set_leader;
        request.target = target;
        return edit(&asker, command.verb, request, name);
    case GroupVerb::loot:
        if (!leads)
            return refuse(GroupCode::not_leader);
        if (command.loot_threshold < msg::min_loot_threshold || command.loot_threshold > msg::max_loot_threshold)
            return refuse(GroupCode::invalid);
        if (command.looter != 0 && group.member(command.looter) == nullptr)
            return refuse(GroupCode::target_not_in_group);
        request.op = GroupOp::loot;
        request.loot_method = command.loot_method;
        request.loot_threshold = command.loot_threshold;
        request.looter = command.looter;
        return edit(&asker, command.verb, request);
    case GroupVerb::convert_to_raid:
        if (!leads)
            return refuse(GroupCode::not_leader);
        if (group.raid)
            return refuse(GroupCode::invalid);
        request.op = GroupOp::raid;
        return edit(&asker, command.verb, request);
    case GroupVerb::difficulty:
        if (!leads)
            return refuse(GroupCode::not_leader);
        // The dungeons have one since 2.4.3, the raids since 3.3.5a.
        if (command.dungeon_difficulty > (m_rules.expansion >= link::Expansion::tbc ? msg::max_dungeon_difficulty : 0) ||
            command.raid_difficulty > (m_rules.expansion >= link::Expansion::wotlk ? msg::max_raid_difficulty : 0))
            return refuse(GroupCode::invalid);
        request.op = GroupOp::difficulty;
        request.dungeon_difficulty = command.dungeon_difficulty;
        request.raid_difficulty = command.raid_difficulty;
        return edit(&asker, command.verb, request);
    case GroupVerb::disband:
        if (!leads)
            return refuse(GroupCode::not_leader);
        request.op = GroupOp::disband;
        return edit(&asker, command.verb, request);
    default: return manage_raid(asker, group, command, request, target, name);
    }
}

void Groups::manage_raid(Player const& asker, GroupState const& group, msg::GroupCommand const& command, msg::GroupEdit request, Guid target,
    std::string const& name)
{
    auto const refuse = [&](GroupCode code) { result(asker, command.verb, code, name); };
    if (!group.raid)
        return refuse(GroupCode::not_raid);
    if (command.verb == GroupVerb::set_assistant ? asker.guid != group.leader : !is_officer(group, asker.guid))
        return refuse(GroupCode::not_leader);
    if (target == 0)
        return refuse(GroupCode::target_not_in_group);
    request.target = target;
    switch (command.verb)
    {
    case GroupVerb::change_subgroup:
        if (command.subgroup >= msg::subgroup_count)
            return refuse(GroupCode::invalid);
        if (group.member(target)->subgroup != command.subgroup && in_subgroup(group, command.subgroup) >= msg::subgroup_size)
            return refuse(GroupCode::subgroup_full);
        request.op = GroupOp::subgroup;
        request.subgroup = command.subgroup;
        break;
    case GroupVerb::swap_subgroup:
        if (command.other == 0 || command.other == target || group.member(command.other) == nullptr)
            return refuse(GroupCode::target_not_in_group);
        request.op = GroupOp::swap;
        request.other = command.other;
        break;
    case GroupVerb::set_assistant:
        request.op = GroupOp::assistant;
        request.on = command.on;
        break;
    case GroupVerb::set_role:
        if (command.role != bits::main_tank && command.role != bits::main_assist)
            return refuse(GroupCode::invalid);
        request.op = GroupOp::role;
        request.flags = command.role;
        request.on = command.on;
        break;
    default: return refuse(GroupCode::invalid);
    }
    edit(&asker, command.verb, request, name);
}

void Groups::edit(Player const* asker, GroupVerb verb, msg::GroupEdit request, std::string name)
{
    request.key = m_next_key;
    m_next_key += 256; // the low bits are the realm's
    request.realm = m_realm;
    ++m_counters.edits;
    auto const route = asker != nullptr ? std::optional{asker->route} : std::nullopt;
    auto const makes = request.op == GroupOp::create ? request.actor : 0;
    auto done = [this, route, verb, makes, name = std::move(name)](std::optional<msg::GroupEditResult> const& reply) {
        auto const code = reply ? code_of(reply->result) : GroupCode::unavailable;
        ++(code == GroupCode::ok ? m_counters.applied : m_counters.refused);
        if (code == GroupCode::busy)
            ++m_counters.busy;
        if (makes != 0 && code == GroupCode::ok) // the others it invited come into this one
            for (auto& [guid, invitation] : m_invitations)
                if (invitation.inviter == makes && invitation.group == 0)
                    invitation.group = reply->group;
        if (!route)
            return;
        auto event = result_event(verb, code);
        event.name = name;
        send(event, *route);
    };
    if (!m_store || !m_store(request, done))
        done(std::nullopt);
}

void Groups::ask(msg::GroupEdit request, std::function<void(GroupCode, std::uint32_t)> done)
{
    request.key = m_next_key;
    m_next_key += 256;
    request.realm = m_realm;
    ++m_counters.edits;
    auto const told = [this, done = std::move(done)](std::optional<msg::GroupEditResult> const& reply) {
        auto const code = reply ? code_of(reply->result) : GroupCode::unavailable;
        ++(code == GroupCode::ok ? m_counters.applied : m_counters.refused);
        done(code, reply ? reply->group : 0);
    };
    if (!m_store || !m_store(request, told))
        told(std::nullopt);
}

void Groups::list_again(std::uint32_t id)
{
    if (auto const* const group = m_mirrors.group(id))
        send_list(*group);
}

// --- The life of a group ---

void Groups::member_stats(Player const& asker, GroupState const* group, Guid target)
{
    auto event = event_of(GroupEventKind::stats);
    event.target = name_of(target);
    auto const* const player = group != nullptr && group->member(target) != nullptr ? m_presence.find(target) : nullptr;
    if (player != nullptr)
    {
        if (auto const it = m_stats.find(target); it != m_stats.end())
            event.stats = it->second;
        event.stats.status |= msg::member_status::online;
    }
    event.full = true;
    event.stats.mask |= stat::status; // not one of its own: as if it did not play
    send(event, asker.route);
}

void Groups::roll(Player const& asker, GroupState const* group, msg::GroupCommand const& command)
{
    if (command.min > command.max || command.max > msg::max_roll)
        return result(asker, command.verb, GroupCode::invalid);
    auto roll = event_of(GroupEventKind::roll);
    roll.actor = {asker.guid, asker.facts.name};
    roll.min = command.min;
    roll.max = command.max;
    roll.roll = std::uniform_int_distribution<std::uint32_t>{command.min, command.max}(m_random);
    if (group == nullptr)
        return send(roll, asker.route);
    send(roll, present(*group));
}

void Groups::ping(Player const& asker, GroupState const& group, msg::GroupCommand const& command)
{
    auto ping = event_of(GroupEventKind::ping);
    ping.actor = {asker.guid, asker.facts.name};
    ping.x = command.x;
    ping.y = command.y;
    Routes routes; // elsewhere, the place means nothing
    for (auto const& member : group.members)
        if (auto const* const player = member.character != asker.guid ? m_presence.find(member.character) : nullptr;
            player != nullptr && player->facts.map == asker.facts.map && player->facts.instance == asker.facts.instance)
            routes.push_back(player->route);
    send(ping, routes);
}

void Groups::raid_icon(Player const& asker, GroupState const& group, msg::GroupCommand const& command)
{
    if (command.icon == msg::raid_icon_list)
    {
        auto list = event_of(GroupEventKind::raid_icons);
        if (auto const it = m_icons.find(group.id); it != m_icons.end())
            for (std::uint8_t i = 0; i < msg::raid_icon_count; ++i)
                if (it->second.at(i) != 0)
                    list.icons.push_back({i, it->second.at(i)});
        return send(list, asker.route);
    }
    if (command.icon >= msg::raid_icon_count)
        return result(asker, command.verb, GroupCode::invalid);
    if (group.raid && !is_officer(group, asker.guid))
        return result(asker, command.verb, GroupCode::not_leader);
    auto const members = present(group);
    auto& icons = m_icons[group.id];
    auto const set = [&](std::uint8_t icon, std::uint64_t target) {
        icons.at(icon) = target;
        auto event = event_of(GroupEventKind::raid_icon);
        event.actor = {asker.guid, asker.facts.name};
        event.icon = icon;
        event.icon_target = target;
        send(event, members);
    };
    // One at most on each target: the clients do not take the other away themselves.
    if (command.icon_target != 0)
        for (std::uint8_t i = 0; i < msg::raid_icon_count; ++i)
            if (i != command.icon && icons.at(i) == command.icon_target)
                set(i, 0);
    set(command.icon, command.icon_target);
}

void Groups::start_check(Player const& asker, GroupState const& group, Clock::time_point now)
{
    if (!is_officer(group, asker.guid))
        return result(asker, GroupVerb::ready_check, GroupCode::not_leader);
    auto& check = m_checks[group.id];
    check = {asker.guid, now + m_limits.ready_check, {asker.guid}};
    auto start = event_of(GroupEventKind::ready_check);
    start.actor = {asker.guid, asker.facts.name};
    start.seconds = static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::seconds>(m_limits.ready_check).count());
    send(start, present(group));
    auto const hearers = answer_routes(group);
    for (auto const& member : group.members)
        if (m_presence.find(member.character) == nullptr) // it is not ready, and will not say so
        {
            check.answered.insert(member.character);
            auto answer = event_of(GroupEventKind::ready_check_answer);
            answer.target = {member.character, member.name};
            send(answer, hearers);
        }
    end_check_when_all_answered(group);
}

void Groups::answer_check(Player const& asker, GroupState const& group, bool is_ready)
{
    auto const it = m_checks.find(group.id);
    if (it == m_checks.end() || !it->second.answered.insert(asker.guid).second)
        return;
    auto answer = event_of(GroupEventKind::ready_check_answer);
    answer.target = {asker.guid, asker.facts.name};
    answer.ready = is_ready;
    send(answer, answer_routes(group));
    end_check_when_all_answered(group);
}

void Groups::end_check_when_all_answered(GroupState const& group)
{
    auto const it = m_checks.find(group.id);
    if (it == m_checks.end() || it->second.answered.size() < group.members.size())
        return;
    finish_check(group.id, it->second);
    m_checks.erase(it);
}

void Groups::finish_check(GroupId id, ReadyCheck const& check)
{
    auto const* const group = m_mirrors.group(id);
    if (group == nullptr)
        return;
    auto done = event_of(GroupEventKind::ready_check_finished);
    done.actor = name_of(check.starter);
    send(done, present(*group));
}

void Groups::stats(ProcessId map, msg::GroupMemberStats const& stats)
{
    ++m_counters.stats;
    auto const* const player = m_presence.find(stats.character);
    if (player == nullptr || player->map != map || stats.epoch < player->epoch)
    {
        ++m_counters.stats_ignored;
        return;
    }
    merge(m_stats[stats.character], stats.stats);
    auto const* const group = m_mirrors.group_of(stats.character);
    if (group == nullptr)
        return;
    Routes routes;
    for (auto const& member : group->members)
        if (auto const* const other = member.character != stats.character && !std::ranges::contains(stats.served, member.character)
                ? m_presence.find(member.character)
                : nullptr)
            routes.push_back(other->route);
    auto event = event_of(GroupEventKind::stats);
    event.target = {stats.character, player->facts.name};
    event.stats = stats.stats;
    send(event, routes);
}

// --- What changed ---

void Groups::changed(GroupState const* before, msg::GroupChanged const* change, GroupState const* after)
{
    // Whoever left, and who put it out: 0, nobody did.
    auto const tell_left = [&](Guid guid, Guid by) {
        if (auto const* const gone = m_presence.find(guid))
        {
            auto left = event_of(GroupEventKind::left);
            if (by != 0)
                left.actor = {by, before != nullptr && before->member(by) != nullptr ? before->member(by)->name : name_of(by).name};
            send(left, gone->route);
        }
    };
    if (change != nullptr && (change->change == msg::GroupChange::left || change->change == msg::GroupChange::disbanded))
        m_quitting.erase(change->character);
    if (after == nullptr)
    {
        if (before == nullptr)
            return;
        m_checks.erase(before->id);
        m_icons.erase(before->id);
        m_leader_away.erase(before->id);
        // One of the last two left: it knows that it did. The other is told that there is no group any more.
        auto const who = change != nullptr ? change->character : 0;
        if (who != 0)
            tell_left(who, change->actor);
        send(event_of(GroupEventKind::disbanded), present(*before, who));
        for (auto const& member : before->members)
            tell_map(member.character);
        return;
    }
    tell(before, change, *after, tell_left);
    for (auto const* const group : {before, after})
        if (group != nullptr)
            for (auto const& member : group->members)
                tell_map(member.character);
    // The new leader may be away too: its predecessor was deleted. (One that is loaded: see arrived().)
    if (m_presence.find(after->leader) != nullptr)
        m_leader_away.erase(after->id);
    else if (before != nullptr && !present(*after).empty())
        m_leader_away.try_emplace(after->id, m_now + leader_wait(after->raid));
    // Those who are in it no more have nothing to answer: the others may all have.
    if (auto const check = m_checks.find(after->id); check != m_checks.end())
    {
        std::erase_if(check->second.answered, [&](Guid guid) { return after->member(guid) == nullptr; });
        end_check_when_all_answered(*after);
    }
}

void Groups::tell(GroupState const* before, msg::GroupChanged const* change, GroupState const& after, std::function<void(Guid, Guid)> const& tell_left)
{
    if (change == nullptr && before == nullptr)
    {
        // Loaded. Those who come are given it when they are ready; one who was there already joined it.
        auto list = event_of(GroupEventKind::list);
        list.group = view(after);
        Routes routes;
        for (auto const& member : after.members)
            if (auto const* const player = m_here.contains(member.character) ? m_presence.find(member.character) : nullptr)
                routes.push_back(player->route);
        return send(list, routes);
    }
    if (change == nullptr)
    {
        for (auto const& member : before->members) // some changes were missed
            if (after.member(member.character) == nullptr)
                tell_left(member.character, 0);
    }
    else if (change->change == msg::GroupChange::left)
    {
        tell_left(change->character, change->actor);
        if (after.member(after.leader) == nullptr)
            return; // it led: who does now comes next, then the list
    }
    else if (change->change == msg::GroupChange::leader)
    {
        auto led = event_of(GroupEventKind::leader_changed);
        led.target = {after.leader, after.member(after.leader) != nullptr ? after.member(after.leader)->name : std::string{}};
        send(led, present(after));
        m_leader_away.erase(after.id);
    }
    send_list(after);
}

} // namespace cm::social
