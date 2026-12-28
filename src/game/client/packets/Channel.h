// SPDX-License-Identifier: MIT
// The chat channels. A request goes from the client to the server, a notice, a list or a count
// from the server to the client:
//
//   CMSG_JOIN_CHANNEL        2.4.3, 3.3.5a: u32 the game data's channel number (0: a custom channel), u8 automatic (1:
//                            the joins of the interface's loading), u8 voice (1 from /join), cstring name (a channel of
//                            the game: its full name in the client's language), cstring password
//                            1.12.1: cstring name, cstring password
//   CMSG_LEAVE_CHANNEL       2.4.3, 3.3.5a: u32 number, cstring full name; 1.12.1: cstring name
//   CMSG_CHANNEL_LIST, _OWNER, _ANNOUNCEMENTS, _MODERATE, CMSG_GET_CHANNEL_MEMBER_COUNT, CMSG_CHANNEL_DISPLAY_LIST
//                            cstring channel (a full name)
//   CMSG_CHANNEL_PASSWORD, _SET_OWNER, _MODERATOR, _UNMODERATOR, _MUTE, _UNMUTE, _INVITE, _KICK, _BAN, _UNBAN
//                            cstring channel, cstring a player's name as typed (or the password)
//   SMSG_CHANNEL_NOTIFY      u8 notice (ChannelNotice), cstring channel, then by notice: a player's GUID (u64), two
//                            (u64, u64), a name (cstring), the rights' change (u64, u8 before, u8 after), YOU_JOINED
//                            (2.4.3, 3.3.5a: u8 channel flags, u32 number, u32 0; 1.12.1: u32 flags, u32 0) or
//                            YOU_LEFT (2.4.3, 3.3.5a: u32 number, u8 suspended; 1.12.1: nothing)
//   SMSG_CHANNEL_LIST        u8 display (2.4.3, 3.3.5a: 1 for the channels pane), cstring channel, u8 channel flags,
//                            u32 n, n × (u64 GUID, u8 member flags)
//   SMSG_CHANNEL_MEMBER_COUNT (2.4.3, 3.3.5a) cstring channel, u8 channel flags, u32 count (3.3.5a's client never asks it)
//
// A name the client sends is read bounded: the client refuses 128 bytes or more for a channel's name or a password.
//
// For who sends them:
//   - Each request is answered with exactly the name it had; a player is never put in a channel it did not ask for. In
//     1.12.1 the refusal not_member frees the place of a channel too.
//   - A change of zone: 1.12.1's client leaves and joins by itself ("Trade - City" in a city). For the others, the server gives
//     the new name, by YOU_JOINED with the same number.
//   - Every member has member_flags::voiced, else its name has a `#` before it.
#pragma once

#include "game/client/tables/gen/Tables.h"

#include <cm/bytes/Expected.h>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cm::client
{

// The most bytes a channel's name, a password or a player's name may have in a request (the client refuses 128 and
// more).
inline constexpr std::size_t max_channel_read = 127;

// A channel's flags, as the client reads them (YOU_JOINED, the list, the count).
namespace channel_flags
{
inline constexpr std::uint8_t custom = 0x01;
inline constexpr std::uint8_t trade = 0x04;
inline constexpr std::uint8_t not_lfg = 0x08;
inline constexpr std::uint8_t general = 0x10;
inline constexpr std::uint8_t city = 0x20;
inline constexpr std::uint8_t lfg = 0x40;
} // namespace channel_flags

// A member's rights, as the client reads them : the owner, a moderator, and 0x04 the
// right to chat (cleared: "X lost chat permission", and `#` before its name in /chatlist).
namespace member_flags
{
inline constexpr std::uint8_t owner = 0x01;
inline constexpr std::uint8_t moderator = 0x02;
inline constexpr std::uint8_t voiced = 0x04;
} // namespace member_flags

// SMSG_CHANNEL_NOTIFY's notices (the same numbers in the three versions; 0x20 and later: 2.4.3 and 3.3.5a).
enum class ChannelNotice : std::uint8_t
{
    joined = 0x00,                // u64 player
    left = 0x01,                  // u64 player
    you_joined = 0x02,            // flags, number, 0
    you_left = 0x03,              // number, suspended
    wrong_password = 0x04,
    not_member = 0x05,
    not_moderator = 0x06,
    password_changed = 0x07,      // u64 player
    owner_changed = 0x08,         // u64 player
    player_not_found = 0x09,      // cstring name
    not_owner = 0x0A,
    channel_owner = 0x0B,         // cstring name
    mode_change = 0x0C,           // u64 player, u8 before, u8 after
    announcements_on = 0x0D,      // u64 player
    announcements_off = 0x0E,     // u64 player
    moderation_on = 0x0F,         // u64 player
    moderation_off = 0x10,        // u64 player
    muted = 0x11,
    player_kicked = 0x12,         // u64 player, u64 by
    banned = 0x13,
    player_banned = 0x14,         // u64 player, u64 by
    player_unbanned = 0x15,       // u64 player, u64 by
    player_not_banned = 0x16,     // cstring name
    player_already_member = 0x17, // u64 player
    invite = 0x18,                // u64 inviter
    invite_wrong_faction = 0x19,
    wrong_faction = 0x1A,
    invalid_name = 0x1B,
    not_moderated = 0x1C,
    player_invited = 0x1D,        // cstring name
    player_invite_banned = 0x1E,  // cstring name
    throttled = 0x1F,
    not_in_area = 0x20,           // 2.4.3 and later
    not_in_lfg = 0x21,            // 2.4.3 and later
};

// What a notice carries after the channel's name.
enum class NoticeBody : std::uint8_t
{
    none,
    player,      // u64
    two_players, // u64, u64
    name,        // cstring
    mode,        // u64, u8, u8
    you_joined,
    you_left,
};
[[nodiscard]] NoticeBody notice_body(ChannelNotice notice) noexcept;
// The notice exists in this version (1.12.1 has none past 0x1F).
[[nodiscard]] bool notice_present(ChannelNotice notice) noexcept;

// CMSG_JOIN_CHANNEL: views into its body.
struct ChannelJoin
{
    std::uint32_t number = 0;   // the game data's channel; 0: a custom one (1.12.1: always 0, it sends none)
    bool automatic = false;
    bool voice = false;
    std::string_view name;
    std::string_view password;
};
[[nodiscard]] cm::expected<ChannelJoin, std::string> read_channel_join(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_channel_join(ChannelJoin const& join); // a test's client

// CMSG_LEAVE_CHANNEL.
struct ChannelLeave
{
    std::uint32_t number = 0;
    std::string_view name;
};
[[nodiscard]] cm::expected<ChannelLeave, std::string> read_channel_leave(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_channel_leave(ChannelLeave const& leave); // a test's client

// The other requests: a channel's name, and a player's name (or the password) for those that name one.
struct ChannelRequest
{
    std::string_view channel;
    std::string_view argument;
};
// `with_argument`: the request names a player (or a password) after the channel.
[[nodiscard]] cm::expected<ChannelRequest, std::string> read_channel_request(std::span<const std::uint8_t> body,
                                                                           bool with_argument);
[[nodiscard]] std::vector<std::uint8_t> write_channel_request(ChannelRequest const& request,
                                                              bool with_argument); // a test's client

// SMSG_CHANNEL_NOTIFY, written with what its notice carries (the rest is ignored).
struct ChannelNotify
{
    ChannelNotice notice = ChannelNotice::you_joined;
    std::string channel;
    std::uint64_t player = 0;
    std::uint64_t other = 0;
    std::string name;
    std::uint8_t before = 0;    // mode_change
    std::uint8_t after = 0;     // mode_change
    std::uint8_t flags = 0;     // you_joined: the channel's
    std::uint32_t number = 0;   // you_joined, you_left: the game data's channel
    bool suspended = false;     // you_left
};
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_channel_notify(ChannelNotify const& notify);
[[nodiscard]] cm::expected<ChannelNotify, std::string> read_channel_notify(std::span<const std::uint8_t> body);

// SMSG_CHANNEL_LIST.
struct ChannelListed
{
    std::uint64_t guid = 0;
    std::uint8_t flags = 0; // member_flags
};
struct ChannelList
{
    bool display = false; // for the channels pane (2.4.3 and later)
    std::string channel;
    std::uint8_t flags = 0;
    std::vector<ChannelListed> members;
};
[[nodiscard]] std::vector<std::uint8_t> write_channel_list(ChannelList const& list);
[[nodiscard]] cm::expected<ChannelList, std::string> read_channel_list(std::span<const std::uint8_t> body);

// SMSG_CHANNEL_MEMBER_COUNT (2.4.3 and later).
struct ChannelCount
{
    std::string channel;
    std::uint8_t flags = 0;
    std::uint32_t count = 0;
};
[[nodiscard]] std::vector<std::uint8_t> write_channel_member_count(ChannelCount const& count);
[[nodiscard]] cm::expected<ChannelCount, std::string> read_channel_member_count(std::span<const std::uint8_t> body);

} // namespace cm::client
