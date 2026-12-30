// SPDX-License-Identifier: MIT
// Guilds. Which one a player is in, and its rank there, are fields of the player (PLAYER_GUILDID, PLAYER_GUILDRANK): without them its client
// shows nothing of the rest, and asks nothing.
//
//   CMSG_GUILD_QUERY          u32 guild; SMSG_GUILD_QUERY_RESPONSE: u32 guild, cstring name (empty: no such guild), 10 cstrings, the names
//                             of its ranks, 5 u32 of its emblem; 3.3.5a: u32 how many ranks
//   CMSG_GUILD_INVITE, _REMOVE, _PROMOTE, _DEMOTE, _LEADER   cstring name as typed (1.12.1's _LEADER: nothing at all for an empty one)
//   CMSG_GUILD_ACCEPT, _DECLINE, _LEAVE, _DISBAND, _INFO, _ROSTER, _DEL_RANK   nothing
//   CMSG_GUILD_MOTD           cstring (1.12.1: nothing at all for an empty one); CMSG_GUILD_INFO_TEXT, CMSG_GUILD_ADD_RANK: cstring
//   CMSG_GUILD_SET_PUBLIC_NOTE, _OFFICER_NOTE   cstring name, cstring note
//   CMSG_GUILD_RANK           u32 rank, u32 rights, cstring name; 2.4.3 and later: what it may take from the bank, 13 u32
//   SMSG_GUILD_INVITE         cstring who invites, cstring guild; SMSG_GUILD_DECLINE: cstring name
//   SMSG_GUILD_INFO           cstring name, its date (u32 day, u32 month, u32 year; 3.3.5a: u32 packed), u32 members, u32 accounts
//   SMSG_GUILD_ROSTER         u32 members, cstring the message of the day, cstring the information, u32 ranks, then each: u32 rights (2.4.3 and
//                             later: u32 money a day, 6 of (u32 rights on a tab, u32 items a day)); then each member: u64, u8 status (0: away), cstring
//                             name, u32 rank, u8 level, u8 class, u8 gender (2.4.3 and later), u32 zone, f32 days since it left (away only),
//                             cstring note, cstring the officers' note
//   SMSG_GUILD_EVENT          u8 GuildNews, u8 n, n cstrings, for some u64 who
//   SMSG_GUILD_COMMAND_RESULT u32 GuildOperation, cstring name, u32 GuildResult
//   MSG_GUILD_PERMISSIONS     2.4.3 and later: nothing; to the client: u32 rank, u32 rights, u32 money a day, u8 tabs, 6 of (u32, u32)
//   MSG_GUILD_BANK_MONEY_WITHDRAWN   2.4.3 and later: nothing; to the client: u32 what is left to take today
//   MSG_GUILD_EVENT_LOG_QUERY 2.4.3 and later: nothing; to the client: u8 n, n of (u8 what, u64 who, u64 to whom (not when it joined or
//                             left), u8 rank (promoted, demoted), u32 seconds ago)
//
// For who sends them:
//   - 10 ranks at most, 3 strings at most in an event: the clients write past their tables. The writers see to it.
//   - The names of the ranks are those of the answer to the query; GuildNews::rank_named changes one, for a client that has it.
#pragma once

#include "game/client/tables/gen/Tables.h"

#include <cm/bytes/Expected.h>

#include <chrono>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cm::client
{

inline constexpr std::size_t max_guild_ranks_shown = 10;

// What a rank may do, as the clients have it.
namespace rank_right
{
inline constexpr std::uint32_t listen = 0x01;
inline constexpr std::uint32_t speak = 0x02;
inline constexpr std::uint32_t officer_listen = 0x04;
inline constexpr std::uint32_t officer_speak = 0x08;
inline constexpr std::uint32_t invite = 0x10;
inline constexpr std::uint32_t remove = 0x20;
inline constexpr std::uint32_t promote = 0x80;
inline constexpr std::uint32_t demote = 0x100;
inline constexpr std::uint32_t motd = 0x1000;
inline constexpr std::uint32_t public_note = 0x2000;
inline constexpr std::uint32_t view_officer_note = 0x4000;
inline constexpr std::uint32_t officer_note = 0x8000;
inline constexpr std::uint32_t information = 0x10000;
inline constexpr std::uint32_t events = 0x100000; // 3.3.5a: those of the guild in the calendar
} // namespace rank_right

namespace member_status
{
inline constexpr std::uint8_t away = 0;
inline constexpr std::uint8_t online = 0x01;
inline constexpr std::uint8_t afk = 0x02;
inline constexpr std::uint8_t dnd = 0x04;
} // namespace member_status

struct GuildMemberLine
{
    std::uint64_t guid = 0;
    std::uint8_t status = member_status::away;
    std::string name;
    std::uint32_t rank = 0;
    std::uint8_t level = 1;
    std::uint8_t class_id = 0;
    std::uint8_t gender = 0;
    std::uint32_t zone = 0;
    float days_away = 0;
    std::string note;
    std::string officer_note;
};
struct GuildRoster
{
    std::string motd;
    std::string info;
    std::vector<std::uint32_t> rights; // of each rank
    std::vector<GuildMemberLine> members;
};
[[nodiscard]] std::vector<std::uint8_t> write_guild_roster(GuildRoster const& roster);
[[nodiscard]] cm::expected<GuildRoster, std::string> read_guild_roster(std::span<const std::uint8_t> body); // a test's client

[[nodiscard]] std::vector<std::uint8_t> write_guild_query_response(std::uint32_t guild, std::string_view name, std::span<const std::string> ranks);
[[nodiscard]] std::vector<std::uint8_t> write_guild_invite(std::string_view inviter, std::string_view guild);
[[nodiscard]] std::vector<std::uint8_t> write_guild_decline(std::string_view name);
[[nodiscard]] std::vector<std::uint8_t> write_guild_info(
    std::string_view name, std::chrono::system_clock::time_point created, std::uint32_t members, std::uint32_t accounts);
[[nodiscard]] std::vector<std::uint8_t> write_guild_permissions(std::uint32_t rank, std::uint32_t rights);
[[nodiscard]] std::vector<std::uint8_t> write_guild_money_left(std::uint32_t copper);

enum class GuildNews : std::uint8_t
{
    promoted = 0,       // by whom, who, the rank's name
    demoted = 1,        // likewise
    motd = 2,           // the text
    joined = 3,         // who; 3.3.5a: its number
    left = 4,           // likewise
    removed = 5,        // who, by whom
    leader_changed = 7, // the former, the new one
    disbanded = 8,
    rank_named = 10,    // the rank's number, its name; 3.3.5a: how many ranks
    roster_changed = 11, // its client asks for it again, if it shows it; 3.3.5a: how many ranks
    signed_on = 12,     // who; its number
    signed_off = 13,    // likewise
};
// `who` goes with the news that have its number, in the client's version.
[[nodiscard]] std::vector<std::uint8_t> write_guild_event(GuildNews news, std::span<const std::string_view> strings, std::uint64_t who = 0);
struct GuildEventRead // a test's client
{
    GuildNews news = GuildNews::motd;
    std::vector<std::string> strings;
    std::uint64_t who = 0;
};
[[nodiscard]] cm::expected<GuildEventRead, std::string> read_guild_event(std::span<const std::uint8_t> body);

enum class GuildOperation : std::uint32_t
{
    create = 0,
    invite = 1,
    quit = 3,
    speak = 13, // in the guild, or among its officers
};
// The numbers are the same in the three versions.
enum class GuildResult : std::uint32_t
{
    ok = 0,
    already_in_guild = 2,     // the client's own player
    other_in_guild = 3,       // "X is already in a guild"
    already_invited = 5,      // "X has already been invited to a guild"
    no_rights = 8,            // of an operation `quit`: the master may not leave
    not_in_guild = 9,
    other_not_in_guild = 10,  // "X is not in your guild"
    not_found = 11,
    not_allied = 12,
    rank_too_high = 13,
    rank_too_low = 14,
    ranks_locked = 17,
    rank_in_use = 18,
    ignoring_you = 19,
};
[[nodiscard]] std::vector<std::uint8_t> write_guild_result(GuildOperation operation, std::string_view name, GuildResult result);

enum class GuildLogLine : std::uint8_t
{
    invited = 1,
    joined = 2,
    promoted = 3,
    demoted = 4,
    removed = 5,
    left = 6,
};
struct GuildLogRow
{
    GuildLogLine what = GuildLogLine::joined;
    std::uint64_t who = 0; // never 0: the client would wait for its name
    std::uint64_t to_whom = 0;
    std::uint8_t rank = 0;
    std::uint32_t seconds_ago = 0;
};
[[nodiscard]] std::vector<std::uint8_t> write_guild_log(std::span<const GuildLogRow> rows);

// ---- What the client asks. Nothing: not as it writes it ----

[[nodiscard]] std::optional<std::uint32_t> read_guild_query(std::span<const std::uint8_t> body);
// A name, a text; nothing at all is an empty one.
[[nodiscard]] std::optional<std::string_view> read_guild_text(std::span<const std::uint8_t> body);
struct GuildNoteChange
{
    std::string_view name;
    std::string_view note;
};
[[nodiscard]] std::optional<GuildNoteChange> read_guild_note(std::span<const std::uint8_t> body);
struct GuildRankChange
{
    std::uint32_t rank = 0;
    std::uint32_t rights = 0;
    std::string_view name;
};
[[nodiscard]] std::optional<GuildRankChange> read_guild_rank(std::span<const std::uint8_t> body);

} // namespace cm::client
