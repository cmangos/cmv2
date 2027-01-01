// SPDX-License-Identifier: MIT
// The people of a realm: /who, /whois, the friends and the ignored, the notices of the server.
//
//   CMSG_WHO               u32 level min, u32 level max (100: none), cstring name, cstring guild, u32 races, u32 classes
//                          (bit n: race n; all bits: any, none: nobody), u32 n (at most 10), n u32 zones, u32 n (at
//                          most 4), n cstring words
//   SMSG_WHO               u32 shown, u32 matched, then each: cstring name, cstring guild, u32 level, u32 class, u32
//                          race, u8 gender (2.4.3 and later), u32 zone
//   CMSG_WHOIS             cstring name; SMSG_WHOIS: cstring text (the 2.4.3 client writes it in its console, 255 bytes
//                          at most)
//   the lists              2.4.3 and later: CMSG_CONTACT_LIST u32 the lists asked (contact_lists bits) →
//                          SMSG_CONTACT_LIST u32 the lists it gives (each one replaced whole), u32 n, n × (u64 GUID,
//                          u32 its lists, cstring note, a friend's: u8 status, not 0: u32 zone, u32 level, u32 class)
//                          1.12.1: CMSG_FRIEND_LIST (no body) → SMSG_FRIEND_LIST u8 n, n × (u64 GUID, u8 status, not 0:
//                          u32 zone, u32 level, u32 class); SMSG_IGNORE_LIST u8 n, n × u64 GUID
//   CMSG_ADD_FRIEND        cstring name, cstring note (2.4.3 and later); CMSG_ADD_IGNORE: cstring name
//   CMSG_DEL_FRIEND        u64 GUID; CMSG_DEL_IGNORE: the same; CMSG_SET_CONTACT_NOTES (2.4.3 and later): u64 GUID,
//                          cstring note (never answered)
//   SMSG_FRIEND_STATUS     u8 result (FriendResult), u64 GUID; added: cstring note (2.4.3 and later); online, or added
//                          online: u8 status, u32 zone, u32 level, u32 class; 3.3.5a: away: u8 status; moved: u32 zone
//   SMSG_MOTD              2.4.3 and later: u32 n, n cstring lines (the client reads 99 bytes of each: motd_lines cuts
//                          them); 1.12.1 has none: system lines
//   SMSG_SERVER_MESSAGE    u32 message (the client's ServerMessages; 3: the text as it is), cstring text (the client
//                          reads 1 023 bytes)
//
// For who sends them:
//   - Friends and ignored: 50 and 25 at most, 100 and 50 in 3.3.5a. Never the GUID 0, nothing after the last line: the list
//     would never be shown.
//   - At the entry the three lists are given (contact_lists::all), even empty; to CMSG_CONTACT_LIST, the friends alone.
#pragma once

#include "game/client/tables/gen/Tables.h"

#include <cm/bytes/Expected.h>

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cm::client
{

// The most the client writes and keeps: zones and words of a /who, its lines (the official servers gave 50 at most).
inline constexpr std::size_t max_who_zones = 10;
inline constexpr std::size_t max_who_words = 4;
inline constexpr std::size_t max_who_lines = 50;
// The most bytes read of a string of these requests (the client writes at most 511).
inline constexpr std::size_t max_people_string = 1024;
// The most bytes of a line of the message of the day, and of a server's message, the client reads (its buffers, but
// the NUL): a longer line would run into the next one.
inline constexpr std::size_t max_motd_line = 99;
inline constexpr std::size_t max_server_message = 1023;

// ---- /who and /whois ----------------------------------------------------------------------------------------------

struct WhoRequest
{
    std::uint32_t level_min = 0;
    std::uint32_t level_max = 100; // the client's "no bound"
    std::string_view name;
    std::string_view guild;
    std::uint32_t races = 0xFFFFFFFF;
    std::uint32_t classes = 0xFFFFFFFF;
    std::vector<std::uint32_t> zones;
    std::vector<std::string_view> words;
};
[[nodiscard]] cm::expected<WhoRequest, std::string> read_who_request(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_who_request(WhoRequest const& request); // a test's client

struct WhoLine
{
    std::string name;
    std::string guild;
    std::uint32_t level = 0;
    std::uint32_t class_id = 0;
    std::uint32_t race = 0;
    std::uint8_t gender = 0; // 2.4.3 and later
    std::uint32_t zone = 0;
};
struct WhoList
{
    std::vector<WhoLine> lines;  // the first max_who_lines are written
    std::uint32_t matched = 0;
};
[[nodiscard]] std::vector<std::uint8_t> write_who(WhoList const& list);
[[nodiscard]] cm::expected<WhoList, std::string> read_who(std::span<const std::uint8_t> body); // a test's client

[[nodiscard]] cm::expected<std::string_view, std::string> read_whois_request(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_whois_request(std::string_view name); // a test's client
[[nodiscard]] std::vector<std::uint8_t> write_whois(std::string_view text);
[[nodiscard]] cm::expected<std::string, std::string> read_whois(std::span<const std::uint8_t> body); // likewise

// ---- Friends and ignored ------------------------------------------------------------------------------------------

namespace contact_lists
{
inline constexpr std::uint32_t friends = 1;
inline constexpr std::uint32_t ignored = 2;
inline constexpr std::uint32_t muted = 4; // the voice chat's
inline constexpr std::uint32_t all = 7;   // the official servers' at each login, even when a list is empty
} // namespace contact_lists

// A friend's status, in bits: it plays, it is away, it is busy.
namespace friend_presence
{
inline constexpr std::uint8_t offline = 0;
inline constexpr std::uint8_t online = 1;
inline constexpr std::uint8_t afk = 1 | 2;
inline constexpr std::uint8_t dnd = 1 | 4;
} // namespace friend_presence

struct ContactLine
{
    std::uint64_t guid = 0;
    std::uint32_t lists = 0; // contact_lists bits
    std::string note;
    std::uint8_t status = friend_presence::offline;
    std::uint32_t zone = 0;
    std::uint32_t level = 0;
    std::uint32_t class_id = 0;
};
struct ContactList
{
    std::uint32_t lists = 0;
    std::vector<ContactLine> lines;
};
// SMSG_CONTACT_LIST (2.4.3 and later): the lines in one of `lists`.
[[nodiscard]] std::vector<std::uint8_t> write_contact_list(ContactList const& list);
[[nodiscard]] cm::expected<ContactList, std::string> read_contact_list(std::span<const std::uint8_t> body);
// SMSG_FRIEND_LIST and SMSG_IGNORE_LIST (1.12.1): the first 255 lines of that list.
[[nodiscard]] std::vector<std::uint8_t> write_friend_list(std::span<const ContactLine> lines);
[[nodiscard]] std::vector<std::uint8_t> write_ignore_list(std::span<const ContactLine> lines);

// The lists a client asks for (1.12.1: its friends).
[[nodiscard]] cm::expected<std::uint32_t, std::string> read_contact_list_request(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_contact_list_request(std::uint32_t lists); // a test's client

struct ContactAdd
{
    std::string_view name;
    std::string_view note; // a friend's, 2.4.3 and later
};
[[nodiscard]] cm::expected<ContactAdd, std::string> read_add_friend(std::span<const std::uint8_t> body);
[[nodiscard]] cm::expected<ContactAdd, std::string> read_add_ignore(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_add_friend(ContactAdd const& add); // a test's client
[[nodiscard]] std::vector<std::uint8_t> write_add_ignore(std::string_view name); // likewise

struct ContactChange
{
    std::uint64_t guid = 0;
    std::string_view note; // CMSG_SET_CONTACT_NOTES only
};
[[nodiscard]] cm::expected<ContactChange, std::string> read_contact_change(std::span<const std::uint8_t> body,
                                                                           bool with_note);
[[nodiscard]] std::vector<std::uint8_t> write_contact_change(ContactChange const& change, bool with_note); // likewise

// SMSG_FRIEND_STATUS's results (the same in the three versions), with the 2.4.3 client's text.
enum class FriendResult : std::uint8_t
{
    not_found = 0,       // "Player not found." (GUID 0: the official servers' answer to a name nobody has)
    list_full = 1,       // "You don't have room for any more friends."
    online = 2,          // "[X] has come online."
    offline = 3,         // "X has gone offline."
    removed = 5,         // "X removed from friends list."
    added_online = 6,    // "X added to friends."
    added_offline = 7,
    already = 8,         // "X is already your friend."
    self = 9,            // "You can't put yourself on your friend list."
    enemy = 10,          // "Friends must be part of your alliance."
    ignore_full = 11,    // "You can't ignore any more players."
    ignore_self = 12,    // "You can't ignore yourself."
    ignore_not_found = 13, // "Player not found."
    ignore_already = 14, // "X is already being ignored."
    ignore_added = 15,   // "X is now being ignored."
    ignore_removed = 16, // "X is no longer being ignored."
    away = 26,           // 3.3.5a: nothing said, its status changes in the list
    moved = 27,          // 3.3.5a: likewise, its zone
    error = 0xFF,        // "Unknown friend response from server.": past those that any version knows
};
struct FriendStatus
{
    FriendResult result = FriendResult::error;
    std::uint64_t guid = 0;
    std::string note;        // added
    std::uint8_t status = 0; // online, added online
    std::uint32_t zone = 0;
    std::uint32_t level = 0;
    std::uint32_t class_id = 0;
};
[[nodiscard]] std::vector<std::uint8_t> write_friend_status(FriendStatus const& status);
[[nodiscard]] cm::expected<FriendStatus, std::string> read_friend_status(std::span<const std::uint8_t> body);

// ---- The server's notices -----------------------------------------------------------------------------------------

// The lines of a message of the day as an administrator writes it, each within max_motd_line: a longer one goes on in the
// next, cut at a space when it has one, never inside a character, a colour (|cAARRGGBB) or a link (|H...|h...|h), and in the
// colour it had. Nothing to show (empty, or only blank lines): none.
[[nodiscard]] std::vector<std::string> motd_lines(std::string_view text);
[[nodiscard]] std::vector<std::uint8_t> write_motd(std::span<const std::string> lines);
[[nodiscard]] cm::expected<std::vector<std::string>, std::string> read_motd(std::span<const std::uint8_t> body);

// SMSG_SERVER_MESSAGE with a text of its own (message 3 in the three versions' ServerMessages: "%s").
[[nodiscard]] std::vector<std::uint8_t> write_server_text(std::string_view text);
[[nodiscard]] cm::expected<std::string, std::string> read_server_text(std::span<const std::uint8_t> body);

} // namespace cm::client
