// SPDX-License-Identifier: MIT
#include "relay/Groups.h"

#include "game/client/Version.h"
#include "game/client/packets/Group.h"

#include <cm/link/Text.h>

#include <algorithm>
#include <utility>

namespace cm::relay
{

namespace lm = link::msg;
namespace stat = link::msg::member_stat;
using client::Opcode;
using client::PartyOperation;
using client::PartyResult;
using lm::GroupCode;
using lm::GroupEventKind;
using lm::GroupVerb;

static_assert(client::member_role::assistant == lm::group_member::assistant && client::member_role::main_tank == lm::group_member::main_tank &&
              client::member_role::main_assist == lm::group_member::main_assist);
static_assert(client::max_group_others + 1 == lm::raid_size);

namespace
{

constexpr std::uint32_t requests_per_second = 20;
constexpr std::uint32_t stats_per_second = 100;

bool same_name(std::string_view a, std::string_view b)
{
    auto const lower = [](unsigned char c) { return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c; };
    return std::ranges::equal(a, b, {}, lower, lower);
}

ChatPacket notification(std::string_view text)
{
    return {Opcode::SMSG_NOTIFICATION, client::write_notification(text)};
}

ChatPacket result(PartyResult what, std::string_view name)
{
    return {Opcode::SMSG_PARTY_COMMAND_RESULT, client::write_party_result(PartyOperation::invite, name, what)};
}

// Asked by the client itself, not by its player: nobody waits for an answer.
bool by_itself(GroupVerb verb)
{
    return verb == GroupVerb::list || verb == GroupVerb::member_stats || verb == GroupVerb::ready_check_answer || verb == GroupVerb::ping ||
           verb == GroupVerb::raid_icon || verb == GroupVerb::decline;
}

std::optional<ChatPacket> render_result(lm::GroupEvent const& event)
{
    switch (event.code)
    {
    // The list says the rest.
    case GroupCode::ok: return event.verb == GroupVerb::invite ? std::optional{result(PartyResult::ok, event.name)} : std::nullopt;
    case GroupCode::player_not_found: return result(PartyResult::no_such_player, event.name);
    case GroupCode::target_not_in_group: return result(PartyResult::not_in_your_party, event.name);
    case GroupCode::already_in_group:
    case GroupCode::already_invited: return result(PartyResult::already_in_group, event.name);
    case GroupCode::not_leader: return result(PartyResult::not_leader, {});
    case GroupCode::full:
    case GroupCode::subgroup_full: return result(PartyResult::party_full, {});
    case GroupCode::not_allied: return result(PartyResult::wrong_faction, {});
    case GroupCode::ignoring_you: return result(PartyResult::ignoring_you, event.name);
    case GroupCode::raid_level: return result(PartyResult::raid_level, {});
    case GroupCode::not_in_group: return by_itself(event.verb) ? std::nullopt : std::optional{result(PartyResult::not_in_group, {})};
    case GroupCode::no_invitation: return by_itself(event.verb) ? std::nullopt : std::optional{notification("This invitation is over.")};
    case GroupCode::not_raid: return by_itself(event.verb) ? std::nullopt : std::optional{notification("This is for a raid only.")};
    case GroupCode::invalid: return by_itself(event.verb) ? std::nullopt : std::optional{notification("You can't do that.")};
    case GroupCode::busy: return notification("Your group has just changed: try again.");
    case GroupCode::unavailable: return by_itself(event.verb) ? std::nullopt : std::optional{notification("The groups cannot be changed now: try again later.")};
    }
    return std::nullopt;
}

ChatPacket list_packet(lm::GroupView const& view, std::uint32_t self)
{
    client::GroupList list;
    list.raid = view.raid;
    list.group = view.group;
    list.leader = view.leader;
    list.loot_method = static_cast<std::uint8_t>(view.loot_method);
    list.looter = view.looter;
    list.loot_threshold = view.loot_threshold;
    list.dungeon_difficulty = view.dungeon_difficulty;
    list.raid_difficulty = view.raid_difficulty;
    list.dungeon = view.dungeon;
    list.members.reserve(view.members.size());
    for (auto const& one : view.members)
        list.members.push_back({one.name, one.character, one.online, one.subgroup, one.flags, one.dungeon_roles});
    return {Opcode::SMSG_GROUP_LIST, client::write_group_list(list, self)};
}

ChatPacket stats_packet(lm::GroupEvent const& event)
{
    auto const& from = event.stats;
    client::MemberStatsLine out;
    auto const has = [&from](std::uint32_t bit) { return (from.mask & bit) != 0; };
    if (has(stat::status))
        out.status = from.status;
    if (has(stat::health))
        out.health = from.health;
    if (has(stat::max_health))
        out.max_health = from.max_health;
    if (has(stat::power_type))
        out.power_type = from.power_type;
    if (has(stat::power))
        out.power = from.power;
    if (has(stat::max_power))
        out.max_power = from.max_power;
    if (has(stat::level))
        out.level = from.level;
    if (has(stat::zone))
        out.zone = from.zone;
    if (has(stat::position))
        out.position = {from.x, from.y};
    return {event.full ? Opcode::SMSG_PARTY_MEMBER_STATS_FULL : Opcode::SMSG_PARTY_MEMBER_STATS,
        client::write_member_stats(event.target.character, out, event.full)};
}

} // namespace

// ---- The session ----

void GroupSession::set(lm::GroupView const& view)
{
    m_members.clear();
    for (auto const& one : view.members)
        m_members.push_back({one.character, one.name});
}

std::uint32_t GroupSession::find(std::string_view name) const
{
    auto const at = std::ranges::find_if(m_members, [name](Member const& one) { return same_name(one.name, name); });
    return at != m_members.end() ? at->character : 0;
}

bool GroupSession::take(Opcode opcode, Clock::time_point now) noexcept
{
    if (now - m_second >= std::chrono::seconds{1})
    {
        m_second = now;
        m_asked = 0;
        m_stats_asked = 0;
    }
    return opcode == Opcode::CMSG_REQUEST_PARTY_MEMBER_STATS ? ++m_stats_asked <= stats_per_second : ++m_asked <= requests_per_second;
}

// ---- What it asks ----

std::vector<Opcode> group_opcodes()
{
    std::vector<Opcode> out{Opcode::CMSG_GROUP_INVITE, Opcode::CMSG_GROUP_ACCEPT, Opcode::CMSG_GROUP_DECLINE, Opcode::CMSG_GROUP_UNINVITE,
        Opcode::CMSG_GROUP_UNINVITE_GUID, Opcode::CMSG_GROUP_SET_LEADER, Opcode::CMSG_GROUP_DISBAND, Opcode::CMSG_LOOT_METHOD,
        Opcode::CMSG_GROUP_RAID_CONVERT, Opcode::CMSG_GROUP_CHANGE_SUB_GROUP, Opcode::CMSG_GROUP_SWAP_SUB_GROUP, Opcode::CMSG_GROUP_ASSISTANT_LEADER,
        Opcode::CMSG_REQUEST_PARTY_MEMBER_STATS, Opcode::MSG_RAID_TARGET_UPDATE, Opcode::MSG_RAID_READY_CHECK, Opcode::MSG_RANDOM_ROLL,
        Opcode::MSG_MINIMAP_PING};
    if (client::since(link::Expansion::tbc))
    {
        out.push_back(Opcode::MSG_PARTY_ASSIGNMENT);
        out.push_back(Opcode::MSG_RAID_READY_CHECK_FINISHED); // of its own clock: ours counts
    }
    return out;
}

std::optional<lm::GroupCommand> group_request(Opcode opcode, std::span<const std::uint8_t> body, GroupSession const& session)
{
    lm::GroupCommand out;
    auto const about = [&out](std::uint64_t guid) {
        out.guid = static_cast<std::uint32_t>(guid);
        return guid >= link::limits::min_character && guid <= link::limits::max_character;
    };
    auto const only = [&out](GroupVerb verb) {
        out.verb = verb;
        return std::optional{out};
    };
    switch (opcode)
    {
    case Opcode::CMSG_GROUP_ACCEPT: return only(GroupVerb::accept);
    case Opcode::CMSG_GROUP_DECLINE: return only(GroupVerb::decline);
    case Opcode::CMSG_GROUP_DISBAND: return only(GroupVerb::leave);
    case Opcode::CMSG_GROUP_RAID_CONVERT: return only(GroupVerb::convert_to_raid);
    case Opcode::CMSG_GROUP_INVITE:
    case Opcode::CMSG_GROUP_UNINVITE:
    {
        auto const name = client::read_group_name(body);
        if (!name)
            return std::nullopt;
        out.target = link::sanitize_text(*name, lm::max_chat_target);
        return only(opcode == Opcode::CMSG_GROUP_INVITE ? GroupVerb::invite : GroupVerb::uninvite);
    }
    case Opcode::CMSG_GROUP_UNINVITE_GUID:
    case Opcode::CMSG_GROUP_SET_LEADER:
    case Opcode::CMSG_REQUEST_PARTY_MEMBER_STATS:
    {
        auto const guid = client::read_group_guid(body);
        if (!guid || !about(*guid))
            return std::nullopt;
        if (opcode == Opcode::CMSG_GROUP_UNINVITE_GUID)
            out.target = link::sanitize_text(client::read_uninvite_reason(body), lm::max_chat_target);
        return only(opcode == Opcode::CMSG_GROUP_UNINVITE_GUID ? GroupVerb::uninvite
                    : opcode == Opcode::CMSG_GROUP_SET_LEADER  ? GroupVerb::set_leader
                                                               : GroupVerb::member_stats);
    }
    case Opcode::CMSG_LOOT_METHOD:
    {
        auto const rules = client::read_loot_rules(body);
        if (!rules || rules->method > static_cast<std::uint32_t>(lm::LootMethod::need_before_greed) || rules->threshold > lm::max_loot_threshold ||
            rules->looter > link::limits::max_character)
            return std::nullopt;
        out.loot_method = static_cast<lm::LootMethod>(rules->method);
        out.loot_threshold = static_cast<std::uint8_t>(rules->threshold);
        out.looter = out.loot_method == lm::LootMethod::master ? static_cast<std::uint32_t>(rules->looter) : 0;
        return only(GroupVerb::loot);
    }
    case Opcode::CMSG_GROUP_CHANGE_SUB_GROUP:
    {
        auto const change = client::read_subgroup_change(body);
        if (!change)
            return std::nullopt;
        out.target = link::sanitize_text(change->name, lm::max_chat_target);
        out.subgroup = change->subgroup;
        return only(GroupVerb::change_subgroup);
    }
    case Opcode::CMSG_GROUP_SWAP_SUB_GROUP:
    {
        auto const swap = client::read_subgroup_swap(body);
        if (!swap)
            return std::nullopt;
        out.target = link::sanitize_text(swap->first, lm::max_chat_target);
        out.guid = session.find(swap->first);
        out.other = session.find(swap->second);
        return only(GroupVerb::swap_subgroup);
    }
    case Opcode::CMSG_GROUP_ASSISTANT_LEADER:
    case Opcode::MSG_PARTY_ASSIGNMENT:
    {
        bool const assistant = opcode == Opcode::CMSG_GROUP_ASSISTANT_LEADER;
        auto const change = assistant ? client::read_assistant_change(body) : client::read_party_assignment(body);
        if (!change || !about(change->guid))
            return std::nullopt;
        out.on = change->on;
        out.role = assistant ? 0 : change->role;
        return only(assistant ? GroupVerb::set_assistant : GroupVerb::set_role);
    }
    case Opcode::MSG_RAID_TARGET_UPDATE:
    {
        auto const icon = client::read_raid_icon(body);
        if (!icon)
            return std::nullopt;
        out.icon = icon->set ? icon->set->icon : lm::raid_icon_list;
        out.icon_target = icon->set ? icon->set->target : 0;
        return only(GroupVerb::raid_icon);
    }
    case Opcode::MSG_RAID_READY_CHECK:
    {
        auto const check = client::read_ready_check(body);
        if (!check)
            return std::nullopt;
        out.on = check->answer.value_or(true);
        return only(check->answer ? GroupVerb::ready_check_answer : GroupVerb::ready_check);
    }
    case Opcode::MSG_RANDOM_ROLL:
    {
        auto const roll = client::read_roll(body);
        if (!roll)
            return std::nullopt;
        out.min = roll->min;
        out.max = roll->max;
        return only(GroupVerb::roll);
    }
    case Opcode::MSG_MINIMAP_PING:
    {
        auto const ping = client::read_minimap_ping(body);
        if (!ping)
            return std::nullopt;
        out.x = ping->x;
        out.y = ping->y;
        return only(GroupVerb::ping);
    }
    default: return std::nullopt;
    }
}

std::optional<ChatPacket> unanswered(lm::GroupCommand const& command)
{
    lm::GroupEvent event;
    event.verb = command.verb;
    event.code = GroupCode::unavailable;
    return render_result(event);
}

// ---- What happens to its group ----

std::vector<ChatPacket> render(lm::GroupEvent const& event, std::uint32_t self, GroupSession& session)
{
    std::vector<ChatPacket> out;
    bool const classic = client::before(link::Expansion::tbc);
    auto const add = [&out](Opcode opcode, std::vector<std::uint8_t> body) { out.push_back({opcode, std::move(body)}); };
    // No group any more. The clients keep the list of a raid until they are given an empty one.
    auto const none = [&] {
        session.clear();
        out.push_back(list_packet({}, self));
    };
    switch (event.kind)
    {
    case GroupEventKind::result:
        if (auto packet = render_result(event))
            out.push_back(std::move(*packet));
        break;
    case GroupEventKind::invited:
        add(Opcode::SMSG_GROUP_INVITE, client::write_group_invite(event.actor.name, event.code == GroupCode::ok));
        break;
    case GroupEventKind::declined: add(Opcode::SMSG_GROUP_DECLINE, client::write_group_name(event.target.name)); break;
    case GroupEventKind::list:
        if (event.group.group == 0)
        {
            if (session.grouped())
                none();
            break;
        }
        session.set(event.group);
        out.push_back(list_packet(event.group, self));
        break;
    case GroupEventKind::left:
        if (event.actor.character != 0)
            add(Opcode::SMSG_GROUP_UNINVITE, {});
        else
            add(Opcode::SMSG_PARTY_COMMAND_RESULT, client::write_party_result(PartyOperation::leave, {}, PartyResult::ok));
        none();
        break;
    case GroupEventKind::disbanded:
        add(Opcode::SMSG_GROUP_DESTROYED, {});
        none();
        break;
    case GroupEventKind::leader_changed: add(Opcode::SMSG_GROUP_SET_LEADER, client::write_group_name(event.target.name)); break;
    case GroupEventKind::stats: out.push_back(stats_packet(event)); break;
    case GroupEventKind::ready_check:
        if (!classic || event.actor.character != self) // 1.12.1's leader would take it for an answer
            add(Opcode::MSG_RAID_READY_CHECK, client::write_ready_check(event.actor.character));
        break;
    case GroupEventKind::ready_check_answer:
        add(classic ? Opcode::MSG_RAID_READY_CHECK : Opcode::MSG_RAID_READY_CHECK_CONFIRM,
            client::write_ready_answer(event.target.character, event.ready));
        break;
    case GroupEventKind::ready_check_finished:
        if (!classic)
            add(Opcode::MSG_RAID_READY_CHECK_FINISHED, {});
        break;
    case GroupEventKind::raid_icon:
        add(Opcode::MSG_RAID_TARGET_UPDATE, client::write_raid_icon(event.actor.character, {event.icon, event.icon_target}));
        break;
    case GroupEventKind::raid_icons:
    {
        std::vector<client::RaidIconSet> icons;
        icons.reserve(event.icons.size());
        for (auto const& one : event.icons)
            icons.push_back({one.icon, one.target});
        add(Opcode::MSG_RAID_TARGET_UPDATE, client::write_raid_icons(icons));
        break;
    }
    case GroupEventKind::roll:
        add(Opcode::MSG_RANDOM_ROLL, client::write_roll(event.min, event.max, event.roll, event.actor.character));
        break;
    case GroupEventKind::ping:
        add(Opcode::MSG_MINIMAP_PING, client::write_minimap_ping(event.actor.character, event.x, event.y));
        break;
    }
    return out;
}

} // namespace cm::relay
