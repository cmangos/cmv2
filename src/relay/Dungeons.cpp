// SPDX-License-Identifier: MIT
#include "relay/Dungeons.h"

#include "game/client/Version.h"
#include "game/client/packets/Group.h"
#include "game/client/packets/Lfg.h"

#include <algorithm>
#include <string_view>
#include <utility>

namespace cm::relay
{

namespace lm = link::msg;
namespace lfg = client::lfg;
using client::Opcode;
using lfg::JoinResult;
using lfg::UpdateType;
using lm::DungeonEventKind;
using lm::DungeonJoin;
using lm::DungeonStatus;
using lm::DungeonVerb;

namespace
{

constexpr std::uint32_t requests_per_second = 10;

using Packets = std::vector<ChatPacket>;

ChatPacket notification(std::string_view text)
{
    return {Opcode::SMSG_NOTIFICATION, client::write_notification(text)};
}

UpdateType update_type(DungeonStatus status)
{
    switch (status)
    {
    case DungeonStatus::now: return UpdateType::now;
    case DungeonStatus::asked: return UpdateType::asked;
    case DungeonStatus::waits: return UpdateType::waits;
    case DungeonStatus::proposed: return UpdateType::proposed;
    case DungeonStatus::found: return UpdateType::found;
    case DungeonStatus::left: return UpdateType::left;
    case DungeonStatus::join_failed: return UpdateType::failed;
    case DungeonStatus::check_aborted: return UpdateType::check_aborted;
    case DungeonStatus::declined: return UpdateType::declined;
    case DungeonStatus::no_answer: return UpdateType::no_answer;
    case DungeonStatus::member_offline: return UpdateType::member_offline;
    }
    return UpdateType::now;
}

ChatPacket update_packet(lfg::Update const& update, bool party)
{
    return {party ? Opcode::SMSG_LFG_UPDATE_PARTY : Opcode::SMSG_LFG_UPDATE_PLAYER, lfg::write_update(update, party)};
}

void add_status(Packets& out, lm::DungeonEvent const& event, bool grouped)
{
    lfg::Update update;
    update.type = static_cast<std::uint8_t>(update_type(event.status));
    update.waits = event.slots.empty() ? 0 : 1;
    update.joined = event.queued || event.proposed ? 1 : 0;
    update.queued = event.queued ? 1 : 0;
    update.dungeons = event.slots;
    if (!event.both)
        return out.push_back(update_packet(update, grouped));
    lfg::Update const nothing{.type = update.type};
    out.push_back(update_packet(grouped ? nothing : update, false));
    out.push_back(update_packet(grouped ? update : nothing, true));
}

std::vector<lfg::Closed> closed_of(lm::DungeonClosed const& one)
{
    std::vector<lfg::Closed> out;
    out.reserve(one.dungeons.size());
    for (auto const& dungeon : one.dungeons)
        out.push_back({dungeon.slot, dungeon.why});
    return out;
}

std::vector<lfg::ClosedTo> closed_of(std::vector<lm::DungeonClosed> const& all)
{
    std::vector<lfg::ClosedTo> out;
    out.reserve(all.size());
    for (auto const& one : all)
        out.push_back({one.character, closed_of(one)});
    return out;
}

void add_join(Packets& out, lm::DungeonEvent const& event)
{
    // The client's words; it has none for what follows them.
    auto const client_says = [&](JoinResult result) {
        lfg::JoinAnswer answer;
        answer.result = static_cast<std::uint32_t>(result);
        answer.check = static_cast<std::uint32_t>(event.check); // the same numbers
        answer.closed = closed_of(event.closed);
        out.push_back({Opcode::SMSG_LFG_JOIN_RESULT, lfg::write_join_answer(answer)});
    };
    switch (event.join)
    {
    case DungeonJoin::ok: return client_says(JoinResult::ok);
    case DungeonJoin::check_failed: return client_says(JoinResult::check_failed);
    case DungeonJoin::player_closed: return client_says(JoinResult::player_closed);
    case DungeonJoin::party_closed: return client_says(JoinResult::party_closed);
    case DungeonJoin::mixed: return client_says(JoinResult::mixed);
    case DungeonJoin::member_away: return client_says(JoinResult::member_away);
    case DungeonJoin::no_such_dungeon: return client_says(JoinResult::no_such_dungeon);
    case DungeonJoin::too_many: return client_says(JoinResult::too_many);
    case DungeonJoin::in_battle: return client_says(JoinResult::in_battle);
    case DungeonJoin::no_role: return client_says(JoinResult::no_role);
    case DungeonJoin::not_leader:
        return out.push_back({Opcode::SMSG_PARTY_COMMAND_RESULT, client::write_party_result(client::PartyOperation::invite, {}, client::PartyResult::not_leader)});
    case DungeonJoin::raids: return out.push_back(notification("The raid browser is not open yet."));
    case DungeonJoin::no_data: return out.push_back(notification("The dungeon finder is not available on this server."));
    case DungeonJoin::unavailable: return out.push_back(notification("The dungeon finder is not available now: try again later."));
    }
}

static_assert(static_cast<int>(lm::DungeonCheck::done) == 1 && static_cast<int>(lm::DungeonCheck::going_on) == 2 &&
              static_cast<int>(lm::DungeonCheck::timed_out) == 3 && static_cast<int>(lm::DungeonCheck::wrong_roles) == 4 &&
              static_cast<int>(lm::DungeonCheck::aborted) == 5 && static_cast<int>(lm::DungeonCheck::refused) == 6);
static_assert(static_cast<int>(lm::DungeonProposalState::failed) == 1 && static_cast<int>(lm::DungeonProposalState::accepted) == 2);

ChatPacket waits_packet(lm::DungeonWaits const& waits)
{
    auto const time = [](std::uint32_t value) { return static_cast<std::int32_t>(value); }; // not known: -1
    static_assert(static_cast<std::int32_t>(lm::DungeonWaits::unknown) == -1);
    return {Opcode::SMSG_LFG_QUEUE_STATUS,
        lfg::write_queue_times({.dungeon = waits.dungeon, .mine = time(waits.mine), .average = time(waits.average), .tank = time(waits.tank),
            .healer = time(waits.healer), .damage = time(waits.damage), .tanks_needed = waits.tanks_needed, .healers_needed = waits.healers_needed,
            .damage_needed = waits.damage_needed, .since = waits.since})};
}

std::uint8_t bit(bool value)
{
    return value ? 1 : 0;
}

ChatPacket proposal_packet(lm::DungeonProposal const& from)
{
    lfg::Proposal out;
    out.dungeon = from.slot;
    out.state = static_cast<std::uint8_t>(from.state);
    out.id = from.id;
    out.silent = bit(from.silent);
    for (auto const& one : from.players)
        out.players.push_back({one.roles, bit(one.self), bit(one.in_dungeon), bit(one.same_group), bit(one.answered), bit(one.accepted)});
    return {Opcode::SMSG_LFG_PROPOSAL_UPDATE, lfg::write_proposal(out)};
}

} // namespace

bool DungeonSession::take(Clock::time_point now) noexcept
{
    if (now - m_second >= std::chrono::seconds{1})
    {
        m_second = now;
        m_asked = 0;
    }
    return ++m_asked <= requests_per_second;
}

std::vector<Opcode> dungeon_opcodes()
{
    if (client::before(link::Expansion::wotlk))
        return {};
    return {Opcode::CMSG_LFG_JOIN, Opcode::CMSG_LFG_LEAVE, Opcode::CMSG_LFG_SET_ROLES, Opcode::CMSG_LFG_PROPOSAL_RESULT, Opcode::CMSG_LFG_BOOT_PLAYER_VOTE,
        Opcode::CMSG_LFG_GET_STATUS, Opcode::CMSG_LFG_GET_PLAYER_INFO, Opcode::CMSG_LFG_GET_PARTY_INFO, Opcode::CMSG_LFG_TELEPORT, Opcode::CMSG_SET_LFG_COMMENT,
        Opcode::CMSG_LFG_SEARCH_JOIN, Opcode::CMSG_LFG_SEARCH_LEAVE};
}

std::variant<std::monostate, lm::DungeonCommand, ChatPacket> dungeon_request(Opcode opcode, std::span<const std::uint8_t> body)
{
    lm::DungeonCommand out;
    auto const only = [&out](DungeonVerb verb) {
        out.verb = verb;
        return out;
    };
    switch (opcode)
    {
    case Opcode::CMSG_LFG_JOIN:
    {
        auto const join = lfg::read_join(body);
        if (!join || join->dungeons.size() > lm::max_dungeon_slots)
            return {};
        out.roles = static_cast<std::uint8_t>(join->roles & lm::all_dungeon_roles);
        out.slots = join->dungeons;
        return only(DungeonVerb::join);
    }
    case Opcode::CMSG_LFG_LEAVE: return only(DungeonVerb::leave);
    case Opcode::CMSG_LFG_GET_STATUS: return only(DungeonVerb::status);
    case Opcode::CMSG_LFG_GET_PLAYER_INFO: return only(DungeonVerb::player_info);
    case Opcode::CMSG_LFG_GET_PARTY_INFO: return only(DungeonVerb::party_info);
    case Opcode::CMSG_LFG_PROPOSAL_RESULT:
    {
        auto const answer = lfg::read_answer(body);
        if (!answer)
            return {};
        out.proposal = answer->id;
        out.accept = answer->accept != 0;
        return only(DungeonVerb::answer);
    }
    case Opcode::CMSG_LFG_SET_ROLES:
    case Opcode::CMSG_LFG_BOOT_PLAYER_VOTE:
    case Opcode::CMSG_LFG_TELEPORT:
    {
        auto const value = lfg::read_byte(body);
        if (!value)
            return {};
        out.roles = opcode == Opcode::CMSG_LFG_SET_ROLES ? static_cast<std::uint8_t>(*value & lm::all_dungeon_roles) : std::uint8_t{0};
        out.accept = opcode == Opcode::CMSG_LFG_BOOT_PLAYER_VOTE && *value != 0;
        return only(opcode == Opcode::CMSG_LFG_SET_ROLES          ? DungeonVerb::roles
                    : opcode == Opcode::CMSG_LFG_BOOT_PLAYER_VOTE ? DungeonVerb::vote
                                                                  : DungeonVerb::enter);
    }
    case Opcode::CMSG_LFG_SEARCH_JOIN:
        if (auto const raid = lfg::read_dungeon(body))
            return ChatPacket{Opcode::SMSG_LFG_SEARCH_RESULTS, lfg::write_no_search_results(*raid)};
        return {};
    default: return {}; // a comment: for the raid browser alone
    }
}

std::vector<ChatPacket> unanswered(lm::DungeonCommand const& command, bool grouped)
{
    Packets out;
    lm::DungeonEvent event;
    switch (command.verb)
    {
    case DungeonVerb::join:
        event.join = DungeonJoin::unavailable;
        add_join(out, event);
        event.status = DungeonStatus::join_failed; // its client believes that it waits
        add_status(out, event, grouped);
        break;
    case DungeonVerb::status:
        event.both = true;
        add_status(out, event, grouped);
        break;
    case DungeonVerb::player_info: out.push_back({Opcode::SMSG_LFG_PLAYER_INFO, lfg::write_player_info({})}); break;
    case DungeonVerb::enter: out.push_back(notification("The dungeon finder is not available now: try again later.")); break;
    default: break;
    }
    return out;
}

std::vector<ChatPacket> forgotten(DungeonSession& session, bool grouped)
{
    if (!session.waits())
        return {};
    session.set_waits(false);
    Packets out;
    lm::DungeonEvent event;
    event.status = DungeonStatus::left;
    event.both = true;
    add_status(out, event, grouped);
    return out;
}

std::vector<ChatPacket> render(lm::DungeonEvent const& event, bool grouped, DungeonSession& session)
{
    Packets out;
    switch (event.kind)
    {
    case DungeonEventKind::join: add_join(out, event); break;
    case DungeonEventKind::status:
        session.set_waits(!event.slots.empty());
        add_status(out, event, grouped);
        break;
    case DungeonEventKind::waits: out.push_back(waits_packet(event.waits)); break;
    case DungeonEventKind::check:
    {
        lfg::RoleCheck check;
        check.state = static_cast<std::uint32_t>(event.check);
        check.begins = bit(event.begins);
        check.dungeons = event.slots;
        for (auto const& one : event.members)
            check.members.push_back({one.character, bit(one.answered), one.roles, one.level});
        if (auto body = lfg::write_role_check(check))
            out.push_back({Opcode::SMSG_LFG_ROLE_CHECK_UPDATE, std::move(*body)});
        break;
    }
    case DungeonEventKind::chosen:
        for (auto const& one : event.members)
            out.push_back({Opcode::SMSG_ROLE_CHOSEN, lfg::write_role_chosen({.guid = one.character, .plays = bit(one.answered), .roles = one.roles})});
        break;
    case DungeonEventKind::proposal: out.push_back(proposal_packet(event.proposal)); break;
    case DungeonEventKind::vote:
        out.push_back({Opcode::SMSG_LFG_BOOT_PLAYER,
            lfg::write_boot_vote({.going_on = bit(event.vote.going_on), .voted = bit(event.vote.voted), .agrees = bit(event.vote.agrees), .victim = event.vote.victim,
                .votes = event.vote.votes, .agree = event.vote.agree, .seconds = event.vote.seconds, .needed = event.vote.needed, .reason = event.vote.reason})});
        break;
    case DungeonEventKind::player_info:
        out.push_back({Opcode::SMSG_LFG_PLAYER_INFO,
            lfg::write_player_info({.random = event.slots, .closed = event.closed.empty() ? std::vector<lfg::Closed>{} : closed_of(event.closed.front())})});
        break;
    case DungeonEventKind::party_info: out.push_back({Opcode::SMSG_LFG_PARTY_INFO, lfg::write_party_info(closed_of(event.closed))}); break;
    case DungeonEventKind::look_again:
        for (auto const slot : event.slots)
            out.push_back({Opcode::SMSG_LFG_OFFER_CONTINUE, lfg::write_dungeon(slot)});
        break;
    case DungeonEventKind::notice:
        switch (event.notice)
        {
        case lm::DungeonNotice::not_open: out.push_back(notification("The dungeons are not open yet: your party is ready, but there is nowhere to go.")); break;
        case lm::DungeonNotice::not_made: out.push_back(notification("Your party could not be made whole: look for a dungeon again.")); break;
        case lm::DungeonNotice::unavailable: out.push_back(notification("The dungeon finder is not available now: try again later.")); break;
        }
        break;
    }
    return out;
}

} // namespace cm::relay
