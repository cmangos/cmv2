// SPDX-License-Identifier: MIT
// The calendar, 3.3.5a only: the versions before give these numbers to other packets. Numbers of events and invitations are u64; "who" is a packed
// GUID; a date is packed as in SMSG_LOGIN_SETTIMESPEED (World.h), by the clock of the realm; no dungeon is 0xFFFFFFFF.
//
// What a client asks (Asked):
//   CMSG_CALENDAR_GET_CALENDAR, _GET_NUM_PENDING   nothing
//   _GET_EVENT            event
//   _GUILD_FILTER         u32 level from, u32 to, u32 lowest rank;  _ARENA_TEAM: u32 team
//   _ADD_EVENT            cstring title, cstring text, u8 type, u8 repeat, u32 how many, u32 dungeon, date, date it is locked, u32 flags; but for an
//                         announcement (0x40): u32 n, n of (who, u8 status, u8 rank)
//   _UPDATE_EVENT         event, own invitation, then as above up to the flags
//   _REMOVE_EVENT         event, own invitation, then u8 from the window of the event, u32 from the menu of the calendar: 17 or 20 bytes
//   _COPY_EVENT           event, own invitation, date
//   _EVENT_INVITE         event, own invitation, cstring name, u8 the event is not there yet, u8 it is a guild's
//   _EVENT_RSVP           event, own invitation, u32 status;  _EVENT_SIGNUP: event, u8 tentative
//   _EVENT_REMOVE_INVITE  who, invitation, own invitation, event
//   _EVENT_STATUS, _EVENT_MODERATOR_STATUS   who, event, invitation, own invitation, u32 status or rank
//   _COMPLAIN             u64 creator, event, invitation
//
// For who answers:
//   - A client that asks for a change, or for an event, asks for nothing more until it is answered. What ends its wait: a List, Opened, Members,
//     Result with an error, SMSG_CALENDAR_CLEAR_PENDING_ACTION; and of the others that have one, `answers` not 0.
//   - Members with no event being written makes it crash: to who asked for it, and to nobody else.
//   - In a List, an event of a player (flags without 0x440) whose invitation is not there too is dropped.
//   - Alert is how an event comes into the calendar of a client: its creator needs it too.
//   - Invited with `signs_up` 1, and Uninvited with 0x400 in its flags, change what the client thinks of its own invitation, whoever they are about:
//     1 and 0x400 for that one alone.
//   - A letter that says that an event is gone, or an invitation: its subject is the creator's GUID in decimal, ':', the title. Without the ':' the
//     client crashes.
#pragma once

#include "game/client/tables/gen/Opcodes.h"

#include <cm/bytes/Expected.h>

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace cm::client::calendar
{

struct Guest // of an event that is added
{
    std::uint64_t guid = 0;
    std::uint8_t status = 0;
    std::uint8_t rank = 0;
};

struct Asked
{
    std::uint64_t event = 0;
    std::uint64_t invite = 0;
    std::uint64_t own_invite = 0;
    std::uint64_t guid = 0;
    std::string title{};
    std::string text{};
    std::uint8_t type = 0;
    std::uint8_t repeat = 0;
    std::uint32_t most = 100;
    std::uint32_t dungeon = 0xFFFFFFFF;
    std::uint32_t time = 0;
    std::uint32_t lock_time = 0;
    std::uint32_t flags = 0;
    std::vector<Guest> guests{};
    std::string name{};
    std::uint8_t not_there = 0;
    std::uint8_t of_a_guild = 0;
    std::uint32_t value = 0; // a status, a rank, a team
    std::uint32_t level_from = 0;
    std::uint32_t level_to = 0;
    std::uint32_t lowest_rank = 0;
};
[[nodiscard]] cm::expected<Asked, std::string> read_asked(Opcode opcode, std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_asked(Opcode opcode, Asked const& asked); // as the client writes them, for the tests

// --- What it is told ---

struct ListedInvite
{
    std::uint64_t event = 0;
    std::uint64_t invite = 0;
    std::uint8_t status = 0;
    std::uint8_t rank = 0;
    std::uint8_t of_the_guild = 0;
    std::uint64_t creator = 0;
};
struct ListedEvent
{
    std::uint64_t event = 0;
    std::string title{};
    std::uint32_t type = 0;
    std::uint32_t time = 0;
    std::uint32_t flags = 0;
    std::uint32_t dungeon = 0xFFFFFFFF;
    std::uint64_t creator = 0;
};
struct RaidReset // seconds, from List::reset_base
{
    std::uint32_t map = 0;
    std::uint32_t period = 0;
    std::uint32_t offset = 0;
};
// SMSG_CALENDAR_SEND_CALENDAR. No raid is bound, no feast is told: its client knows those of its own data.
struct List
{
    std::vector<ListedInvite> invites{};
    std::vector<ListedEvent> events{};
    std::uint32_t unix_now = 0; // the same moment twice
    std::uint32_t now = 0;
    std::uint32_t lockouts = 0; // how many follow: none here
    std::uint32_t reset_base = 1'135'753'200;
    std::vector<RaidReset> resets{};
    std::uint32_t feasts = 0; // likewise
};

struct EventGuest
{
    std::uint64_t guid = 0;
    std::uint8_t level = 0;
    std::uint8_t status = 0;
    std::uint8_t rank = 0;
    std::uint8_t of_the_guild = 0;
    std::uint64_t invite = 0;
    std::uint32_t answered_at = 0;
    std::string notes{};
};
struct Opened // SMSG_CALENDAR_SEND_EVENT
{
    std::uint8_t made = 0; // 0 opened, 1 new, 2 a copy
    std::uint64_t creator = 0;
    std::uint64_t event = 0;
    std::string title{};
    std::string text{};
    std::uint8_t type = 0;
    std::uint8_t repeat = 0;
    std::uint32_t most = 100;
    std::uint32_t dungeon = 0xFFFFFFFF;
    std::uint32_t flags = 0;
    std::uint32_t time = 0;
    std::uint32_t lock_time = 0;
    std::uint32_t guild = 0;
    std::vector<EventGuest> guests{};
};

struct Member
{
    std::uint64_t guid = 0;
    std::uint8_t level = 0;
};
struct Members // SMSG_CALENDAR_FILTER_GUILD
{
    std::vector<Member> members{};
};

struct Invited // SMSG_CALENDAR_EVENT_INVITE
{
    std::uint64_t guid = 0;
    std::uint64_t event = 0;
    std::uint64_t invite = 0;
    std::uint8_t level = 0;
    std::uint8_t status = 0;
    std::uint8_t signs_up = 0; // 1: the time follows
    std::uint32_t answered_at = 0;
    std::uint8_t answers = 0;
};
struct Uninvited // SMSG_CALENDAR_EVENT_INVITE_REMOVED
{
    std::uint64_t guid = 0;
    std::uint64_t event = 0;
    std::uint32_t flags = 0;
    std::uint8_t answers = 0;
};
struct StatusNow // SMSG_CALENDAR_EVENT_STATUS
{
    std::uint64_t guid = 0;
    std::uint64_t event = 0;
    std::uint32_t time = 0;
    std::uint32_t flags = 0;
    std::uint8_t status = 0;
    std::uint8_t answers = 0;
    std::uint32_t answered_at = 0;
};
struct RankNow // SMSG_CALENDAR_EVENT_MODERATOR_STATUS_ALERT
{
    std::uint64_t guid = 0;
    std::uint64_t event = 0;
    std::uint8_t rank = 0;
    std::uint8_t answers = 0;
};
struct Alert // SMSG_CALENDAR_EVENT_INVITE_ALERT
{
    std::uint64_t event = 0;
    std::string title{};
    std::uint32_t time = 0;
    std::uint32_t flags = 0;
    std::uint32_t type = 0;
    std::uint32_t dungeon = 0xFFFFFFFF;
    std::uint64_t invite = 0;
    std::uint8_t status = 0;
    std::uint8_t rank = 0;
    std::uint64_t creator = 0;
    std::uint64_t by = 0;
};
struct PutOut // SMSG_CALENDAR_EVENT_INVITE_REMOVED_ALERT
{
    std::uint64_t event = 0;
    std::uint32_t time = 0;
    std::uint32_t flags = 0;
    std::uint8_t status = 9; // anything but 0 and 9: a letter says so
};
struct Removed // SMSG_CALENDAR_EVENT_REMOVED_ALERT
{
    std::uint8_t answers = 0;
    std::uint64_t event = 0;
    std::uint32_t time = 0;
};
struct Changed // SMSG_CALENDAR_EVENT_UPDATED_ALERT
{
    std::uint8_t answers = 0;
    std::uint64_t event = 0;
    std::uint32_t old_time = 0;
    std::uint32_t flags = 0;
    std::uint32_t time = 0;
    std::uint8_t type = 0;
    std::uint32_t dungeon = 0xFFFFFFFF;
    std::string title{};
    std::string text{};
    std::uint8_t repeat = 0;
    std::uint32_t most = 100;
    std::uint32_t lock_time = 0;
};
struct Result // SMSG_CALENDAR_COMMAND_RESULT; without an error, the client waits on
{
    std::uint32_t command = 0;
    std::string unused{};
    std::string name{};
    std::uint32_t error = 0;
};
struct Pending // SMSG_CALENDAR_SEND_NUM_PENDING
{
    std::uint32_t count = 0;
};

// The errors, by their number in the client. The others show nothing, and it waits on.
enum class Error : std::uint32_t
{
    guild_events_exceeded = 1,
    events_exceeded = 2,
    other_invites_exceeded = 4, // name
    no_rights = 5,
    no_such_event = 6,
    not_invited = 7,
    internal = 8,
    not_in_guild = 9,
    already_invited = 10, // name
    player_not_found = 11,
    not_allied = 12,
    ignoring_you = 13, // name
    invites_exceeded = 14,
    invalid_date = 16,
    needs_title = 19,
    passed = 20,
    locked = 21,
    creator_stays = 22,
    no_such_invite = 29,
    no_guild_invites = 38,
    invalid_sign_up = 39,
};

// Any of those above.
template <class Told>
[[nodiscard]] std::vector<std::uint8_t> write(Told const& told);
template <class Told>
[[nodiscard]] cm::expected<Told, std::string> read(std::span<const std::uint8_t> body); // as the client does, for the tests

} // namespace cm::client::calendar
