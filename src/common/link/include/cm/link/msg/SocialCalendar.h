// SPDX-License-Identifier: MIT
// The calendar of 3.3.5a: events of a player, of a guild, announcements of a guild, and who is invited.
//
//   relay → the social service       CalendarCommand (stream): what a player asks
//   the social service → the store   CalendarAsk: the same. The store holds the events, does it if it may be done, and says who must hear what
//   the social service → relay       CalendarEvent (stream): a part of that, for those who play
//
// Dates are the client's: the clock on the wall of the realm, without a time zone, in one number (minute, hour, weekday, day - 1, month - 1,
// year - 2000, from the lowest bits up). 0: none.
//
// A client that asks for a change does nothing more with its calendar until it is answered: each CalendarCommand has one CalendarEvent with
// `answer`, whatever happens.
#pragma once

#include <cm/link/Limits.h>
#include <cm/link/Message.h>
#include <cm/link/msg/Social.h>
#include <cm/link/msg/SocialMap.h>

#include <cstdint>
#include <string>
#include <vector>

namespace cm::link
{

namespace msg
{

inline constexpr std::size_t max_calendar_title = 127;  // bytes: what the client has room for
inline constexpr std::size_t max_calendar_text = 1023;
inline constexpr std::size_t max_calendar_guests = 100; // of one event, as the client counts them
inline constexpr std::size_t max_calendar_entries = 1000; // of one player: his, those he is invited to, his guild's
inline constexpr std::size_t max_calendar_notices = 512;
inline constexpr std::uint32_t no_calendar_dungeon = 0xFFFFFFFF;

namespace calendar_flag // the client's numbers
{
inline constexpr std::uint32_t player = 0x001;
inline constexpr std::uint32_t locked = 0x010; // nobody answers any more
inline constexpr std::uint32_t approves = 0x020; // who accepts is confirmed
inline constexpr std::uint32_t announcement = 0x040;
inline constexpr std::uint32_t guild = 0x400; // its members sign up
inline constexpr std::uint32_t of_a_guild = announcement | guild;
} // namespace calendar_flag

enum class GuestStatus : std::uint8_t // the client's numbers
{
    invited,
    accepted,
    declined,
    confirmed,
    out,
    standby,
    signed_up,
    not_signed_up,
    tentative,
    removed,
};

enum class GuestRank : std::uint8_t // likewise
{
    player,
    moderator,
    creator,
};

struct CalendarGuest
{
    std::uint32_t invite = 0; // its number; 0: not invited yet
    std::uint32_t event = 0;
    std::uint32_t character = 0;
    std::uint8_t level = 0;
    GuestStatus status = GuestStatus::invited;
    GuestRank rank = GuestRank::player;
    bool of_the_guild = false; // whose event it is
    std::uint32_t answered_at = 0;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.invite);
        io.u32(self.event);
        io.u32(self.character, 0, limits::max_character);
        io.u8(self.level);
        io.enumeration(self.status, GuestStatus::removed);
        io.enumeration(self.rank, GuestRank::creator);
        io.boolean(self.of_the_guild);
        io.u32(self.answered_at);
    }
    friend bool operator==(CalendarGuest const&, CalendarGuest const&) = default;
};

struct CalendarEntry
{
    std::uint32_t id = 0;
    std::uint32_t creator = 0;
    // NOLINTBEGIN(readability-redundant-member-init): GCC wants them, here and below
    std::string title{};
    std::string text{};
    // NOLINTEND(readability-redundant-member-init)
    std::uint8_t type = 0;   // raid, dungeon, battle, meeting, other
    std::uint8_t repeat = 0; // never, each week, each two weeks, each month
    std::uint32_t dungeon = no_calendar_dungeon;
    std::uint32_t time = 0;
    std::uint32_t lock_time = 0;
    std::uint32_t flags = 0;
    std::uint32_t guild = 0;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.id);
        io.u32(self.creator, 0, limits::max_character);
        io.string(self.title, max_calendar_title);
        io.string(self.text, max_calendar_text);
        io.u8(self.type, 0, 4);
        io.u8(self.repeat, 0, 3);
        io.u32(self.dungeon);
        io.u32(self.time);
        io.u32(self.lock_time);
        io.u32(self.flags);
        io.u32(self.guild);
    }
    friend bool operator==(CalendarEntry const&, CalendarEntry const&) = default;
};

enum class CalendarVerb : std::uint8_t
{
    list,       // everything
    pending,    // how many invitations wait for an answer
    open,       // `event`
    members,    // of its guild, of `min_level` to `max_level`, of the rank `rank_index` or above
    add,        // `entry`, `guests`
    update,     // `event`, `entry`
    remove,     // `event`
    copy,       // `event`, to `entry.time`
    invite,     // `name`, to `event`; 0: to one that is being written (`entry.flags`)
    answer,     // `event`, its own invitation: `status`
    sign_up,    // `event`, of its guild: `status`
    uninvite,   // `event`, `invite`: another's, or its own
    set_status, // `event`, `invite`, `status`
    set_rank,   // `event`, `invite`, `rank`
    complain,   // `event`, its own invitation: it goes
};

struct CalendarRequest
{
    CalendarVerb verb = CalendarVerb::list;
    std::uint32_t now = 0; // the time of the realm, as its clients have it
    std::uint32_t event = 0;
    std::uint32_t invite = 0;
    CalendarEntry entry{};
    // NOLINTBEGIN(readability-redundant-member-init)
    std::vector<CalendarGuest> guests{};
    std::string name{};
    // NOLINTEND(readability-redundant-member-init)
    GuestStatus status = GuestStatus::invited;
    GuestRank rank = GuestRank::player;
    std::uint32_t min_level = 0;
    std::uint32_t max_level = 0;
    std::uint32_t rank_index = 0;

    static void fields(auto& self, auto& io)
    {
        io.enumeration(self.verb, CalendarVerb::complain);
        io.u32(self.now);
        io.u32(self.event);
        io.u32(self.invite);
        io.object(self.entry);
        io.list(self.guests, max_calendar_guests);
        io.string(self.name, max_chat_target);
        io.enumeration(self.status, GuestStatus::removed);
        io.enumeration(self.rank, GuestRank::creator);
        io.u32(self.min_level);
        io.u32(self.max_level);
        io.u32(self.rank_index);
    }
    friend bool operator==(CalendarRequest const&, CalendarRequest const&) = default;
};

enum class CalendarNewsKind : std::uint8_t
{
    list,         // `entries` (without their texts), and in `guests` its own invitations
    pending,      // `count`
    opened,       // `entries` (one), all its `guests`; `made`: it is new, or a copy
    members,      // `guests`
    error,        // `error`, `name`
    done,         // nothing to show
    alert,        // it is invited to `entries`, or its guild has a new one; `guests` (one): its invitation, `by`
    invited,      // `guests` (one) comes to the event
    uninvited,    // `guests` (one) does not any more; `entries` (one)
    put_out,      // it is not invited any more to `entries`
    status,       // `guests` (one) of `entries`
    rank,         // `guests` (one)
    changed,      // `entries` (one), whose time was `old_time`
    removed,      // `entries` (one)
    complained,
};

enum class CalendarError : std::uint8_t
{
    none,
    internal, // later
    guild_events_exceeded,
    events_exceeded,
    invites_exceeded,       // of this event
    other_invites_exceeded, // of `name`
    no_rights,
    no_such_event,
    not_invited,
    no_such_invite,
    not_in_guild,
    already_invited, // `name`
    player_not_found,
    not_allied,
    ignoring_you, // `name`
    invalid_date,
    needs_title,
    passed,
    locked,
    creator_stays,
    no_guild_invites, // its members sign up
    invalid_sign_up,
};

enum class CalendarMade : std::uint8_t // the client's numbers
{
    opened,
    added,
    copied,
};

struct CalendarNews
{
    CalendarNewsKind kind = CalendarNewsKind::done;
    bool answer = false; // to who asked
    CalendarError error = CalendarError::none;
    std::string name;
    std::uint32_t count = 0;
    CalendarMade made = CalendarMade::opened;
    std::vector<CalendarEntry> entries;
    std::vector<CalendarGuest> guests;
    std::uint32_t old_time = 0;
    std::uint32_t by = 0; // who invites

    static void fields(auto& self, auto& io)
    {
        io.enumeration(self.kind, CalendarNewsKind::complained);
        io.boolean(self.answer);
        io.enumeration(self.error, CalendarError::invalid_sign_up);
        io.string(self.name, limits::name);
        io.u32(self.count);
        io.enumeration(self.made, CalendarMade::copied);
        io.list(self.entries, max_calendar_entries);
        io.list(self.guests, max_calendar_entries);
        io.u32(self.old_time);
        io.u32(self.by, 0, limits::max_character);
    }
    friend bool operator==(CalendarNews const&, CalendarNews const&) = default;
};

// Relay → the social service (stream, 0x2008).
struct CalendarCommand
{
    static constexpr Opcode opcode{0x2008};
    static constexpr MessageClass message_class = MessageClass::stream;

    std::uint64_t session = 0;
    std::uint32_t account = 0;
    std::uint32_t character = limits::min_character;
    CalendarRequest request;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.session);
        io.u32(self.account);
        io.u32(self.character, limits::min_character, limits::max_character);
        io.object(self.request);
    }
    friend bool operator==(CalendarCommand const&, CalendarCommand const&) = default;
};

struct CalendarNotice
{
    std::vector<std::uint32_t> to; // characters
    CalendarNews news;

    static void fields(auto& self, auto& io)
    {
        io.list(self.to, max_recipients);
        io.object(self.news);
    }
    friend bool operator==(CalendarNotice const&, CalendarNotice const&) = default;
};

struct CalendarDone
{
    std::vector<CalendarNotice> notices; // each player's in this order

    static void fields(auto& self, auto& io) { io.list(self.notices, max_calendar_notices); }
    friend bool operator==(CalendarDone const&, CalendarDone const&) = default;
};

// The social service → the store (0x1830). Not asked again: who hears no answer looks at its calendar.
struct CalendarAsk
{
    static constexpr Opcode opcode{0x1830};
    static constexpr MessageClass message_class = MessageClass::command;
    using Reply = CalendarDone;

    std::uint8_t realm = 1;
    std::uint32_t account = 0;
    std::uint32_t character = limits::min_character;
    bool two_sides = false; // the factions share their calendars
    CalendarRequest request;

    static void fields(auto& self, auto& io)
    {
        io.u8(self.realm, 1, 255);
        io.u32(self.account);
        io.u32(self.character, limits::min_character, limits::max_character);
        io.boolean(self.two_sides);
        io.object(self.request);
    }
    friend bool operator==(CalendarAsk const&, CalendarAsk const&) = default;
};

// The social service → relay (stream, 0x2089).
struct CalendarEvent
{
    static constexpr Opcode opcode{0x2089};
    static constexpr MessageClass message_class = MessageClass::stream;

    std::vector<std::uint64_t> sessions;
    CalendarNews news;

    static void fields(auto& self, auto& io)
    {
        io.list(self.sessions, max_recipients);
        io.object(self.news);
    }
    friend bool operator==(CalendarEvent const&, CalendarEvent const&) = default;
};

// The family, for Registry.h.
using SocialCalendarFamily = TypeList<CalendarGuest, CalendarEntry, CalendarRequest, CalendarNews, CalendarCommand, CalendarNotice, CalendarDone, CalendarAsk,
                                      CalendarEvent>;

} // namespace msg

} // namespace cm::link
