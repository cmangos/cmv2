// SPDX-License-Identifier: MIT
#include "relay/Guilds.h"

#include "game/client/Version.h"
#include "game/client/packets/Guild.h"

#include <cm/link/Text.h>

#include <algorithm>
#include <array>
#include <map>
#include <string>
#include <utility>

namespace cm::relay
{

namespace lm = link::msg;
using client::GuildNews;
using client::GuildOperation;
using client::GuildResult;
using client::Opcode;
using lm::GuildCode;
using lm::GuildEventKind;
using lm::GuildVerb;

namespace
{

constexpr std::uint32_t requests_per_second = 20;
constexpr std::size_t max_waited = 100;
constexpr float seconds_a_day = 86'400.0F;

namespace ours = lm::guild_right;
namespace its = client::rank_right;
struct Right
{
    std::uint32_t link;
    std::uint32_t client;
};
constexpr std::array rights_table{Right{ours::chat_listen, its::listen}, Right{ours::chat_speak, its::speak}, Right{ours::officer_listen, its::officer_listen},
    Right{ours::officer_speak, its::officer_speak}, Right{ours::invite, its::invite}, Right{ours::remove, its::remove}, Right{ours::promote, its::promote},
    Right{ours::demote, its::demote}, Right{ours::set_motd, its::motd}, Right{ours::edit_public_note, its::public_note},
    Right{ours::view_officer_note, its::view_officer_note}, Right{ours::edit_officer_note, its::officer_note}, Right{ours::edit_info, its::information}};

ChatPacket notification(std::string_view text)
{
    return {Opcode::SMSG_NOTIFICATION, client::write_notification(text)};
}

ChatPacket result(GuildResult what, std::string_view name = {}, GuildOperation operation = GuildOperation::invite)
{
    return {Opcode::SMSG_GUILD_COMMAND_RESULT, client::write_guild_result(operation, name, what)};
}

ChatPacket news(GuildNews what, std::vector<std::string_view> const& strings, std::uint64_t who = 0)
{
    return {Opcode::SMSG_GUILD_EVENT, client::write_guild_event(what, strings, who)};
}

// Asked by the client itself, not by its player: nobody waits for a line.
bool by_itself(GuildVerb verb)
{
    return verb == GuildVerb::roster || verb == GuildVerb::query || verb == GuildVerb::permissions || verb == GuildVerb::event_log ||
           verb == GuildVerb::decline;
}

std::optional<ChatPacket> render_result(lm::GuildEvent const& event)
{
    if (by_itself(event.verb))
        return std::nullopt;
    switch (event.code)
    {
    case GuildCode::ok:
        // The news say the rest.
        return event.verb == GuildVerb::invite  ? std::optional{result(GuildResult::ok, event.name)}
               : event.verb == GuildVerb::leave ? std::optional{result(GuildResult::ok, event.name, GuildOperation::quit)}
                                                : std::nullopt;
    case GuildCode::not_in_guild: return result(GuildResult::not_in_guild);
    case GuildCode::player_not_found: return result(GuildResult::not_found, event.name);
    case GuildCode::not_in_your_guild: return result(GuildResult::other_not_in_guild, event.name);
    case GuildCode::already_in_guild:
        return event.verb == GuildVerb::accept ? result(GuildResult::already_in_guild) : result(GuildResult::other_in_guild, event.name);
    case GuildCode::already_invited: return result(GuildResult::already_invited, event.name);
    case GuildCode::no_invitation: return notification("This invitation is over.");
    case GuildCode::no_rights: return result(GuildResult::no_rights);
    case GuildCode::rank_too_high: return result(GuildResult::rank_too_high, event.name);
    case GuildCode::rank_too_low: return result(GuildResult::rank_too_low, event.name);
    case GuildCode::leader_leave: return result(GuildResult::no_rights, {}, GuildOperation::quit);
    case GuildCode::not_allied: return result(GuildResult::not_allied);
    case GuildCode::ranks_locked: return result(event.verb == GuildVerb::rank_delete ? GuildResult::rank_in_use : GuildResult::ranks_locked);
    case GuildCode::ignoring_you: return result(GuildResult::ignoring_you, event.name);
    case GuildCode::invalid: return notification("You can't do that.");
    case GuildCode::busy: return notification("Your guild has just changed: try again.");
    case GuildCode::unavailable: return notification("The guilds cannot be reached now: try again later.");
    }
    return std::nullopt;
}

ChatPacket roster_packet(lm::GuildEvent const& event)
{
    client::GuildRoster out;
    out.motd = event.text;
    out.info = event.info;
    for (auto const& one : event.ranks)
        out.rights.push_back(client_rights(one.rights));
    out.members.reserve(event.roster.size());
    for (auto const& one : event.roster)
    {
        auto& line = out.members.emplace_back();
        line.guid = one.character;
        line.status = !one.online ? client::member_status::away
                                  : static_cast<std::uint8_t>(client::member_status::online | (one.afk ? client::member_status::afk : 0) |
                                                              (one.dnd ? client::member_status::dnd : 0));
        line.name = one.name;
        line.rank = one.rank;
        line.level = one.level;
        line.class_id = one.class_id;
        line.gender = one.gender;
        line.zone = one.zone;
        line.days_away = static_cast<float>(one.offline_s) / seconds_a_day;
        line.note = one.public_note;
        line.officer_note = one.officer_note;
    }
    return {Opcode::SMSG_GUILD_ROSTER, client::write_guild_roster(out)};
}

ChatPacket log_packet(lm::GuildEvent const& event, std::chrono::system_clock::time_point now)
{
    using Line = client::GuildLogLine;
    using Kind = lm::GuildLogKind;
    auto const seconds = std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count();
    std::vector<client::GuildLogRow> rows;
    for (auto const& one : event.log)
    {
        client::GuildLogRow row;
        bool const alone = one.kind == Kind::joined || one.kind == Kind::left;
        row.what = one.kind == Kind::invited    ? Line::invited
                   : one.kind == Kind::joined   ? Line::joined
                   : one.kind == Kind::promoted ? Line::promoted
                   : one.kind == Kind::demoted  ? Line::demoted
                   : one.kind == Kind::removed  ? Line::removed
                                                : Line::left;
        row.who = alone ? one.target : one.actor;
        row.to_whom = alone ? 0 : one.target;
        row.rank = one.rank;
        row.seconds_ago = static_cast<std::uint32_t>(std::clamp<std::int64_t>(seconds - one.at, 0, 0xFFFFFFFF));
        if (row.who != 0) // a character that is no more
            rows.push_back(row);
    }
    return {Opcode::MSG_GUILD_EVENT_LOG_QUERY, client::write_guild_log(rows)};
}

} // namespace

std::uint32_t client_rights(std::uint32_t rights) noexcept
{
    std::uint32_t out = 0;
    for (auto const& one : rights_table)
        out |= (rights & one.link) != 0 ? one.client : 0;
    // The events of the guild in the calendar: a right that the store does not keep. Who may change its information arranges them.
    if (client::since(link::Expansion::wotlk) && (rights & ours::edit_info) != 0)
        out |= its::events;
    return out;
}

std::uint32_t link_rights(std::uint32_t rights) noexcept
{
    std::uint32_t out = 0;
    for (auto const& one : rights_table)
        out |= (rights & one.client) != 0 ? one.link : 0;
    return out;
}

// ---- The session ----

bool GuildSession::take(Clock::time_point now) noexcept
{
    if (now - m_second >= std::chrono::seconds{1})
    {
        m_second = now;
        m_count = 0;
    }
    return ++m_count <= requests_per_second;
}

void GuildSession::asked(std::uint32_t guild, Clock::time_point now)
{
    if (m_waited.empty())
        m_asked = now;
    if (m_waited.size() < max_waited)
        m_waited.insert(guild);
}

std::vector<std::uint32_t> GuildSession::take_waited(Clock::time_point now)
{
    if (m_waited.empty() || now - m_asked < ask_guilds_again)
        return {};
    m_asked = now;
    return {m_waited.begin(), m_waited.end()};
}

// ---- What it asks ----

std::vector<Opcode> guild_opcodes()
{
    std::vector<Opcode> out{Opcode::CMSG_GUILD_QUERY, Opcode::CMSG_GUILD_INVITE, Opcode::CMSG_GUILD_ACCEPT, Opcode::CMSG_GUILD_DECLINE, Opcode::CMSG_GUILD_INFO,
        Opcode::CMSG_GUILD_ROSTER, Opcode::CMSG_GUILD_PROMOTE, Opcode::CMSG_GUILD_DEMOTE, Opcode::CMSG_GUILD_LEAVE, Opcode::CMSG_GUILD_REMOVE,
        Opcode::CMSG_GUILD_DISBAND, Opcode::CMSG_GUILD_LEADER, Opcode::CMSG_GUILD_MOTD, Opcode::CMSG_GUILD_RANK, Opcode::CMSG_GUILD_ADD_RANK,
        Opcode::CMSG_GUILD_DEL_RANK, Opcode::CMSG_GUILD_SET_PUBLIC_NOTE, Opcode::CMSG_GUILD_SET_OFFICER_NOTE, Opcode::CMSG_GUILD_INFO_TEXT};
    if (client::since(link::Expansion::tbc))
    {
        out.push_back(Opcode::MSG_GUILD_PERMISSIONS);
        out.push_back(Opcode::MSG_GUILD_BANK_MONEY_WITHDRAWN);
        out.push_back(Opcode::MSG_GUILD_EVENT_LOG_QUERY);
    }
    return out;
}

GuildRequest guild_request(Opcode opcode, std::span<const std::uint8_t> body)
{
    lm::GuildCommand out;
    auto const only = [&out](GuildVerb verb) {
        out.verb = verb;
        return GuildRequest{out};
    };
    auto const named = [&](GuildVerb verb) {
        auto const name = client::read_guild_text(body);
        if (!name)
            return GuildRequest{};
        out.target = link::sanitize_text(*name, lm::max_chat_target);
        return only(verb);
    };
    auto const written = [&](GuildVerb verb) {
        auto const text = client::read_guild_text(body);
        if (!text)
            return GuildRequest{};
        out.text = link::sanitize_text(*text, lm::max_guild_text_bytes);
        return only(verb);
    };
    auto const noted = [&](GuildVerb verb) {
        auto const note = client::read_guild_note(body);
        if (!note)
            return GuildRequest{};
        out.target = link::sanitize_text(note->name, lm::max_chat_target);
        out.text = link::sanitize_text(note->note, lm::max_guild_text_bytes);
        return only(verb);
    };
    switch (opcode)
    {
    case Opcode::CMSG_GUILD_QUERY:
        if (auto const guild = client::read_guild_query(body); guild && *guild != 0)
        {
            out.guild = *guild;
            return only(GuildVerb::query);
        }
        return {};
    case Opcode::CMSG_GUILD_INVITE: return named(GuildVerb::invite);
    case Opcode::CMSG_GUILD_REMOVE: return named(GuildVerb::remove);
    case Opcode::CMSG_GUILD_PROMOTE: return named(GuildVerb::promote);
    case Opcode::CMSG_GUILD_DEMOTE: return named(GuildVerb::demote);
    case Opcode::CMSG_GUILD_LEADER: return named(GuildVerb::set_leader);
    case Opcode::CMSG_GUILD_MOTD: return written(GuildVerb::motd);
    case Opcode::CMSG_GUILD_INFO_TEXT: return written(GuildVerb::info_text);
    case Opcode::CMSG_GUILD_ADD_RANK: return written(GuildVerb::rank_add);
    case Opcode::CMSG_GUILD_SET_PUBLIC_NOTE: return noted(GuildVerb::public_note);
    case Opcode::CMSG_GUILD_SET_OFFICER_NOTE: return noted(GuildVerb::officer_note);
    case Opcode::CMSG_GUILD_RANK:
        if (auto const rank = client::read_guild_rank(body); rank && rank->rank < client::max_guild_ranks_shown)
        {
            out.rank = static_cast<std::uint8_t>(rank->rank);
            out.rights = link_rights(rank->rights);
            out.text = link::sanitize_text(rank->name, lm::max_guild_text_bytes);
            return only(GuildVerb::rank_edit);
        }
        return {};
    case Opcode::CMSG_GUILD_ACCEPT: return only(GuildVerb::accept);
    case Opcode::CMSG_GUILD_DECLINE: return only(GuildVerb::decline);
    case Opcode::CMSG_GUILD_INFO: return only(GuildVerb::info);
    case Opcode::CMSG_GUILD_ROSTER: return only(GuildVerb::roster);
    case Opcode::CMSG_GUILD_LEAVE: return only(GuildVerb::leave);
    case Opcode::CMSG_GUILD_DISBAND: return only(GuildVerb::disband);
    case Opcode::CMSG_GUILD_DEL_RANK: return only(GuildVerb::rank_delete);
    case Opcode::MSG_GUILD_PERMISSIONS: return only(GuildVerb::permissions);
    case Opcode::MSG_GUILD_EVENT_LOG_QUERY: return only(GuildVerb::event_log);
    // There is no bank.
    case Opcode::MSG_GUILD_BANK_MONEY_WITHDRAWN: return ChatPacket{opcode, client::write_guild_money_left(0)};
    default: return {};
    }
}

std::optional<ChatPacket> unanswered(lm::GuildCommand const& command)
{
    lm::GuildEvent event;
    event.verb = command.verb;
    event.code = GuildCode::unavailable;
    return render_result(event);
}

// ---- What happens to its guild ----

std::vector<ChatPacket> render(lm::GuildEvent const& event, std::uint32_t self, GuildSession& session, std::chrono::system_clock::time_point now)
{
    std::vector<ChatPacket> out;
    auto const& actor = event.actor.name;
    auto const& target = event.target.name;
    auto const who = event.target.character;
    switch (event.kind)
    {
    case GuildEventKind::result:
        if (auto packet = render_result(event))
            out.push_back(std::move(*packet));
        break;
    case GuildEventKind::invited: out.push_back({Opcode::SMSG_GUILD_INVITE, client::write_guild_invite(actor, event.name)}); break;
    case GuildEventKind::declined: out.push_back({Opcode::SMSG_GUILD_DECLINE, client::write_guild_decline(target)}); break;
    case GuildEventKind::joined: out.push_back(news(GuildNews::joined, {target}, who)); break;
    case GuildEventKind::left:
        if (who != self) // it is told that it quit
            out.push_back(news(GuildNews::left, {target}, who));
        break;
    case GuildEventKind::removed: out.push_back(news(GuildNews::removed, {target, actor})); break;
    case GuildEventKind::promoted: out.push_back(news(GuildNews::promoted, {actor, target, event.name})); break;
    case GuildEventKind::demoted: out.push_back(news(GuildNews::demoted, {actor, target, event.name})); break;
    case GuildEventKind::leader_changed: out.push_back(news(GuildNews::leader_changed, {actor, target})); break;
    case GuildEventKind::motd: out.push_back(news(GuildNews::motd, {event.text})); break;
    case GuildEventKind::disbanded: out.push_back(news(GuildNews::disbanded, {})); break;
    case GuildEventKind::signed_on: out.push_back(news(GuildNews::signed_on, {target}, who)); break;
    case GuildEventKind::signed_off: out.push_back(news(GuildNews::signed_off, {target}, who)); break;
    case GuildEventKind::ranks_changed:
    {
        auto const count = std::to_string(event.count);
        for (auto const& one : event.ranks)
            if (one.rank < client::max_guild_ranks_shown)
            {
                auto const number = std::to_string(one.rank);
                out.push_back(news(GuildNews::rank_named, {number, one.name, count}));
            }
        out.push_back(news(GuildNews::roster_changed, {count}));
        break;
    }
    case GuildEventKind::roster: out.push_back(roster_packet(event)); break;
    case GuildEventKind::info:
        // Whose account each character is, nobody says here: as many as the members.
        out.push_back({Opcode::SMSG_GUILD_INFO,
            client::write_guild_info(event.name, std::chrono::system_clock::time_point{std::chrono::seconds{event.created_at}}, event.count, event.count)});
        break;
    case GuildEventKind::query:
    {
        session.answered(event.guild);
        std::vector<std::string> ranks;
        ranks.reserve(event.ranks.size());
        for (auto const& one : event.ranks)
            ranks.push_back(one.name);
        out.push_back({Opcode::SMSG_GUILD_QUERY_RESPONSE, client::write_guild_query_response(event.guild, event.name, ranks)});
        break;
    }
    case GuildEventKind::event_log: out.push_back(log_packet(event, now)); break;
    case GuildEventKind::permissions:
        out.push_back({Opcode::MSG_GUILD_PERMISSIONS,
            client::write_guild_permissions(event.rank, event.ranks.empty() ? 0 : client_rights(event.ranks.front().rights))});
        break;
    }
    if (client::before(link::Expansion::tbc))
        std::erase_if(out, [](ChatPacket const& one) { return !client::present(one.opcode); });
    return out;
}

} // namespace cm::relay
