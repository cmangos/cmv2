// SPDX-License-Identifier: MIT
#include "relay/Calendar.h"

#include "game/client/Version.h"
#include "game/client/packets/Calendar.h"
#include "game/client/packets/World.h"

#include <cm/link/Limits.h>
#include <cm/link/Text.h>

#include <algorithm>
#include <string>
#include <utility>

namespace cm::relay
{

namespace lm = link::msg;
namespace cal = client::calendar;
using client::Opcode;
using lm::CalendarNewsKind;
using lm::CalendarVerb;

namespace
{

constexpr std::uint32_t requests_per_second = 10;
constexpr std::uint8_t other_type = 4;
constexpr std::uint8_t last_repeat = 3;

ChatPacket error(cal::Error what, std::string name = {})
{
    cal::Result out;
    out.name = std::move(name);
    out.error = static_cast<std::uint32_t>(what);
    return {Opcode::SMSG_CALENDAR_COMMAND_RESULT, cal::write(out)};
}

cal::Error error_of(lm::CalendarError what)
{
    using enum lm::CalendarError;
    switch (what)
    {
    case none:
    case internal: return cal::Error::internal;
    case guild_events_exceeded: return cal::Error::guild_events_exceeded;
    case events_exceeded: return cal::Error::events_exceeded;
    case invites_exceeded: return cal::Error::invites_exceeded;
    case other_invites_exceeded: return cal::Error::other_invites_exceeded;
    case no_rights: return cal::Error::no_rights;
    case no_such_event: return cal::Error::no_such_event;
    case not_invited: return cal::Error::not_invited;
    case no_such_invite: return cal::Error::no_such_invite;
    case not_in_guild: return cal::Error::not_in_guild;
    case already_invited: return cal::Error::already_invited;
    case player_not_found: return cal::Error::player_not_found;
    case not_allied: return cal::Error::not_allied;
    case ignoring_you: return cal::Error::ignoring_you;
    case invalid_date: return cal::Error::invalid_date;
    case needs_title: return cal::Error::needs_title;
    case passed: return cal::Error::passed;
    case locked: return cal::Error::locked;
    case creator_stays: return cal::Error::creator_stays;
    case no_guild_invites: return cal::Error::no_guild_invites;
    case invalid_sign_up: return cal::Error::invalid_sign_up;
    }
    return cal::Error::internal;
}

std::uint32_t narrow(std::uint64_t number)
{
    return number <= 0xFFFFFFFF ? static_cast<std::uint32_t>(number) : 0; // 0 is nobody's
}

std::uint8_t byte(auto value)
{
    return static_cast<std::uint8_t>(value);
}

lm::CalendarEntry entry_of(cal::Asked const& asked)
{
    return {.title = link::sanitize_text(asked.title, lm::max_calendar_title), .text = link::sanitize_text(asked.text, lm::max_calendar_text),
        .type = std::min(asked.type, other_type), .repeat = asked.repeat > last_repeat ? std::uint8_t{0} : asked.repeat, .dungeon = asked.dungeon, .time = asked.time,
        .lock_time = asked.lock_time, .flags = asked.flags};
}

// The first of a list that the social service gives with one.
template <class T>
T first(std::vector<T> const& of)
{
    return of.empty() ? T{} : of.front();
}

ChatPacket list(lm::CalendarNews const& news, std::chrono::system_clock::time_point now)
{
    cal::List out;
    out.unix_now = static_cast<std::uint32_t>(std::chrono::system_clock::to_time_t(now));
    out.now = client::packed_time(now);
    for (auto const& one : news.entries)
        out.events.push_back({.event = one.id, .title = one.title, .type = one.type, .time = one.time, .flags = one.flags, .dungeon = one.dungeon, .creator = one.creator});
    for (auto const& one : news.guests)
    {
        auto const event = std::ranges::find(news.entries, one.event, &lm::CalendarEntry::id);
        out.invites.push_back({.event = one.event, .invite = one.invite, .status = byte(one.status), .rank = byte(one.rank), .of_the_guild = byte(one.of_the_guild),
            .creator = event != news.entries.end() ? event->creator : 0U});
    }
    return {Opcode::SMSG_CALENDAR_SEND_CALENDAR, cal::write(out)};
}

ChatPacket opened(lm::CalendarNews const& news)
{
    auto const entry = first(news.entries);
    cal::Opened out{.made = byte(news.made), .creator = entry.creator, .event = entry.id, .title = entry.title, .text = entry.text, .type = entry.type, .repeat = entry.repeat,
        .dungeon = entry.dungeon, .flags = entry.flags, .time = entry.time, .lock_time = entry.lock_time, .guild = entry.guild};
    for (auto const& one : news.guests)
        out.guests.push_back({.guid = one.character, .level = one.level, .status = byte(one.status), .rank = byte(one.rank), .of_the_guild = byte(one.of_the_guild),
            .invite = one.invite, .answered_at = one.answered_at});
    return {Opcode::SMSG_CALENDAR_SEND_EVENT, cal::write(out)};
}

} // namespace

bool CalendarSession::take(Clock::time_point now) noexcept
{
    if (now - m_second >= std::chrono::seconds{1})
    {
        m_second = now;
        m_asked = 0;
    }
    return ++m_asked <= requests_per_second;
}

std::vector<Opcode> calendar_opcodes()
{
    if (client::before(link::Expansion::wotlk))
        return {};
    return {Opcode::CMSG_CALENDAR_GET_CALENDAR, Opcode::CMSG_CALENDAR_GET_NUM_PENDING, Opcode::CMSG_CALENDAR_GET_EVENT, Opcode::CMSG_CALENDAR_GUILD_FILTER,
        Opcode::CMSG_CALENDAR_ARENA_TEAM, Opcode::CMSG_CALENDAR_ADD_EVENT, Opcode::CMSG_CALENDAR_UPDATE_EVENT, Opcode::CMSG_CALENDAR_REMOVE_EVENT,
        Opcode::CMSG_CALENDAR_COPY_EVENT, Opcode::CMSG_CALENDAR_EVENT_INVITE, Opcode::CMSG_CALENDAR_EVENT_RSVP, Opcode::CMSG_CALENDAR_EVENT_SIGNUP,
        Opcode::CMSG_CALENDAR_EVENT_REMOVE_INVITE, Opcode::CMSG_CALENDAR_EVENT_STATUS, Opcode::CMSG_CALENDAR_EVENT_MODERATOR_STATUS, Opcode::CMSG_CALENDAR_COMPLAIN};
}

ChatPacket calendar_unavailable()
{
    return error(cal::Error::internal);
}

std::variant<lm::CalendarCommand, ChatPacket> calendar_request(Opcode opcode, std::span<const std::uint8_t> body, std::uint32_t now)
{
    auto const asked = cal::read_asked(opcode, body);
    if (!asked)
        return calendar_unavailable();
    lm::CalendarCommand out;
    auto& request = out.request;
    request.now = now;
    request.event = narrow(asked->event);
    request.invite = narrow(asked->invite);
    auto const only = [&](CalendarVerb verb) {
        request.verb = verb;
        return out;
    };
    switch (opcode)
    {
    case Opcode::CMSG_CALENDAR_GET_CALENDAR: return only(CalendarVerb::list);
    case Opcode::CMSG_CALENDAR_GET_NUM_PENDING: return only(CalendarVerb::pending);
    case Opcode::CMSG_CALENDAR_GET_EVENT: return only(CalendarVerb::open);
    case Opcode::CMSG_CALENDAR_GUILD_FILTER:
        request.min_level = asked->level_from;
        request.max_level = asked->level_to;
        request.rank_index = asked->lowest_rank;
        return only(CalendarVerb::members);
    case Opcode::CMSG_CALENDAR_ADD_EVENT:
        if (asked->guests.size() > lm::max_calendar_guests)
            return error(cal::Error::invites_exceeded);
        for (auto const& one : asked->guests)
            if (one.guid != 0 && one.guid <= link::limits::max_character)
                request.guests.push_back(
                    {.character = static_cast<std::uint32_t>(one.guid), .rank = one.rank == byte(lm::GuestRank::player) ? lm::GuestRank::player : lm::GuestRank::moderator});
        request.entry = entry_of(*asked);
        return only(CalendarVerb::add);
    case Opcode::CMSG_CALENDAR_UPDATE_EVENT: request.entry = entry_of(*asked); return only(CalendarVerb::update);
    case Opcode::CMSG_CALENDAR_REMOVE_EVENT: return only(CalendarVerb::remove);
    case Opcode::CMSG_CALENDAR_COPY_EVENT: request.entry.time = asked->time; return only(CalendarVerb::copy);
    case Opcode::CMSG_CALENDAR_EVENT_INVITE:
        if (asked->not_there != 0)
            request.event = 0;
        else if (request.event == 0)
            return error(cal::Error::no_such_event);
        request.entry.flags = asked->of_a_guild != 0 ? lm::calendar_flag::guild : lm::calendar_flag::player;
        request.name = link::sanitize_text(asked->name, lm::max_chat_target);
        return only(CalendarVerb::invite);
    case Opcode::CMSG_CALENDAR_EVENT_RSVP:
    case Opcode::CMSG_CALENDAR_EVENT_STATUS:
        if (asked->value > static_cast<std::uint32_t>(lm::GuestStatus::removed))
            return error(cal::Error::no_rights);
        request.status = static_cast<lm::GuestStatus>(asked->value);
        return only(opcode == Opcode::CMSG_CALENDAR_EVENT_RSVP ? CalendarVerb::answer : CalendarVerb::set_status);
    case Opcode::CMSG_CALENDAR_EVENT_SIGNUP:
        request.status = asked->value != 0 ? lm::GuestStatus::tentative : lm::GuestStatus::signed_up;
        return only(CalendarVerb::sign_up);
    case Opcode::CMSG_CALENDAR_EVENT_REMOVE_INVITE: return only(CalendarVerb::uninvite);
    case Opcode::CMSG_CALENDAR_EVENT_MODERATOR_STATUS:
        if (asked->value > static_cast<std::uint32_t>(lm::GuestRank::creator))
            return error(cal::Error::no_rights);
        request.rank = static_cast<lm::GuestRank>(asked->value);
        return only(CalendarVerb::set_rank);
    case Opcode::CMSG_CALENDAR_COMPLAIN: return only(CalendarVerb::complain);
    default: return ChatPacket{Opcode::SMSG_CALENDAR_CLEAR_PENDING_ACTION, {}}; // a team of an arena: there is none yet
    }
}

std::vector<ChatPacket> render(lm::CalendarEvent const& event, std::uint32_t character, std::chrono::system_clock::time_point now)
{
    auto const& news = event.news;
    auto const entry = first(news.entries);
    auto const guest = first(news.guests);
    bool const own = guest.character == character;
    auto const answers = byte(news.answer);
    switch (news.kind)
    {
    case CalendarNewsKind::list: return {list(news, now)};
    case CalendarNewsKind::pending: return {{Opcode::SMSG_CALENDAR_SEND_NUM_PENDING, cal::write(cal::Pending{.count = news.count})}};
    case CalendarNewsKind::opened: return {opened(news)};
    case CalendarNewsKind::members:
    {
        cal::Members out;
        for (auto const& one : news.guests)
            out.members.push_back({.guid = one.character, .level = one.level});
        return {{Opcode::SMSG_CALENDAR_FILTER_GUILD, cal::write(out)}};
    }
    case CalendarNewsKind::error: return {error(error_of(news.error), news.name)};
    case CalendarNewsKind::done: return {{Opcode::SMSG_CALENDAR_CLEAR_PENDING_ACTION, {}}};
    case CalendarNewsKind::alert:
        return {{Opcode::SMSG_CALENDAR_EVENT_INVITE_ALERT,
            cal::write(cal::Alert{.event = entry.id, .title = entry.title, .time = entry.time, .flags = entry.flags, .type = entry.type, .dungeon = entry.dungeon,
                .invite = guest.invite, .status = byte(guest.status), .rank = byte(guest.rank), .creator = entry.creator, .by = news.by})}};
    case CalendarNewsKind::invited:
        return {{Opcode::SMSG_CALENDAR_EVENT_INVITE,
            cal::write(cal::Invited{.guid = guest.character, .event = guest.event, .invite = guest.invite, .level = guest.level, .status = byte(guest.status),
                .signs_up = byte(own && guest.event != 0), .answered_at = guest.answered_at, .answers = answers})}};
    case CalendarNewsKind::uninvited:
        return {{Opcode::SMSG_CALENDAR_EVENT_INVITE_REMOVED,
            cal::write(cal::Uninvited{.guid = guest.character, .event = entry.id, .flags = own ? entry.flags : entry.flags & ~lm::calendar_flag::guild, .answers = answers})}};
    case CalendarNewsKind::put_out:
        return {{Opcode::SMSG_CALENDAR_EVENT_INVITE_REMOVED_ALERT, cal::write(cal::PutOut{.event = entry.id, .time = entry.time, .flags = entry.flags})}};
    case CalendarNewsKind::status:
        return {{Opcode::SMSG_CALENDAR_EVENT_STATUS,
            cal::write(cal::StatusNow{.guid = guest.character, .event = entry.id, .time = entry.time, .flags = entry.flags, .status = byte(guest.status), .answers = answers,
                .answered_at = guest.answered_at})}};
    case CalendarNewsKind::rank:
        return {{Opcode::SMSG_CALENDAR_EVENT_MODERATOR_STATUS_ALERT,
            cal::write(cal::RankNow{.guid = guest.character, .event = entry.id, .rank = byte(guest.rank), .answers = answers})}};
    case CalendarNewsKind::changed:
        return {{Opcode::SMSG_CALENDAR_EVENT_UPDATED_ALERT,
            cal::write(cal::Changed{.answers = answers, .event = entry.id, .old_time = news.old_time, .flags = entry.flags, .time = entry.time, .type = entry.type,
                .dungeon = entry.dungeon, .title = entry.title, .text = entry.text, .repeat = entry.repeat, .lock_time = entry.lock_time})}};
    case CalendarNewsKind::removed:
        return {{Opcode::SMSG_CALENDAR_EVENT_REMOVED_ALERT, cal::write(cal::Removed{.answers = answers, .event = entry.id, .time = entry.time})}};
    case CalendarNewsKind::complained: return {{Opcode::SMSG_COMPLAIN_RESULT, {0, 0x0C}}}; // said by the calendar, which waits no more
    }
    return {};
}

} // namespace cm::relay
