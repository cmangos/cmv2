// SPDX-License-Identifier: MIT
// The players' chat. A request goes from the client to the server
// (read_chat_request), a line from the server to the client (write_chat_line):
//
//   CMSG_MESSAGECHAT            u32 type, u32 language, [cstring target (whisper) or channel (channel)], cstring text
//                               (empty only for AFK and DND); an add-on's message: language −1 (language_addon,
//                               Languages.h), its text "prefix TAB message", up to max_addon_text() bytes
//   SMSG_MESSAGECHAT            u8 type, u32 language, then
//                                 1.12.1  a channel's: cstring channel, u32 the sender's rank in it (0); then u64
//                                         sender; say, party, yell: u64 sender again
//                                 2.4.3   u64 sender, u32 0, [cstring channel: CHANNEL], u64 target (say and yell: the
//                                         sender again, as the official servers wrote it; a whisper's: 0)
//                                 3.3.5a  u64 sender, u32 0, [a GM's: u32 n, its name], [cstring channel], u64 target
//                               then u32 n, the text (n with its NUL), u8 tag (chat_tag); a GM's in 2.4.3: then
//                               u32 n, its name
//   SMSG_GM_MESSAGECHAT         the same, from a game master who shows it (2.4.3 and later): its name with it (its
//                               client shows the badge and needs not ask the name)
//   SMSG_CHAT_PLAYER_NOT_FOUND  cstring name: the client writes "No player named '%s' is currently playing."
//   SMSG_CHAT_WRONG_FACTION     empty: "You can only whisper to members of your alliance."
//   SMSG_CHAT_RESTRICTED        u8 kind (ChatRestriction): the client's own text, in its language; 1.12.1: empty, and one
//                               text for all: write_chat_refusal says the kind there otherwise
//   SMSG_CHAT_NOT_IN_PARTY      3.3.5a: u32 the type of what was said: "You aren't in a party." of a party's, "You are not in a raid." of a
//                               raid's, its leader's and its warnings
//   SMSG_NOTIFICATION           cstring text (a line in the middle of the screen, in English)
//   CMSG_TEXT_EMOTE             u32 text emote (EmotesText), u32 sound index (-1: none), u64 target
//   SMSG_TEXT_EMOTE             u64 sender, u32 text emote, u32 sound index, u32 n, the target's name (n with its NUL;
//                               none: n 1, one NUL)
//   CMSG_EMOTE                  u32 emote (Emotes)
//   SMSG_EMOTE                  u32 emote, u64 unit
//   CMSG_STANDSTATECHANGE       u32 stand state (UNIT_FIELD_BYTES_1's low byte: stand 0, sit 1, sleep 3, kneel 8...)
//
// Only the players' types are written (say, yell, emote, whisper, party, raid, guild, channel, the system's line...):
// a monster's and a battleground's system lines lay out otherwise (their sender's name).
//
// For who sends them:
//   - A length counts its text's end, and nothing follows: one byte too many, and the line is dropped without a word.
//   - The sender of a player's line is a player: with a creature's GUID the line is lost.
//   - 3.3.5a's leader of a party speaks as CHAT_MSG_PARTY_LEADER, not CHAT_MSG_PARTY: read as the party's, once he is known
//     to be its leader, and told as such.
//   - An add-on's message is told as it was sent, bytes that are no text with it.
//   - Lines told before the player is in the world are kept and shown then; in 1.12.1 and 2.4.3 the text emotes are lost.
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

// The tag of a chat line, as bits: the client shows <AFK>, <DND> or the GM's badge (GM before DND, DND before AFK). 1.12.1
// has one value instead (1, 2, 3: GM): written as the GM's, else AFK's, else DND's, and read back as these.
namespace chat_tag
{
inline constexpr std::uint8_t afk = 1;
inline constexpr std::uint8_t dnd = 2;
inline constexpr std::uint8_t gm = 4;
} // namespace chat_tag

// SMSG_CHAT_RESTRICTED's kind: the client's three texts.
enum class ChatRestriction : std::uint8_t
{
    restricted = 0, // "Trial accounts cannot send unlimited tells..."
    throttled = 1,  // "The number of messages that can be sent is limited, please wait to send another message."
    squelched = 2,  // "Your chat and mail privileges have been temporarily suspended."
};

// The most a client's line may carry (bytes read): the client sends at most 255 characters (its ChatParserParseText);
// a longer one is read, then cut (cut_chat_text).
inline constexpr std::size_t max_chat_read = 4096;
// The most bytes of an add-on's message, its prefix included: 2 999, what the clients send; 2 047 in 1.12.1, whose client
// copies it over its own stack past them.
[[nodiscard]] std::size_t max_addon_text() noexcept;
// The most characters a line keeps (the client's 255): UTF-8 characters, never one cut in two.
inline constexpr std::size_t max_chat_characters = 255;

// A client's request (CMSG_MESSAGECHAT): views into its body.
struct ChatRequest
{
    ChatType type = ChatType::CHAT_MSG_SAY;
    std::uint32_t language = 0;
    std::string_view target; // a whisper's receiver, a channel's name, as the client typed it; empty for the others
    std::string_view text;
};
// Its type is one of this version (find_chat_type), its strings bounded, nothing after them.
[[nodiscard]] cm::expected<ChatRequest, std::string> read_chat_request(std::span<const std::uint8_t> body);
// A test's client.
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_chat_request(ChatRequest const& request);

// At most max_chat_characters UTF-8 characters of `text` (a character's continuation bytes stay with it).
[[nodiscard]] std::string_view cut_chat_text(std::string_view text) noexcept;

// A command: `.` or `!`, then another character, but `..` and `!!`
// (a text that starts so is said as written).
[[nodiscard]] bool is_chat_command(std::string_view text) noexcept;
// The types whose text may be a command: say, yell, emote, whisper,
// party (and party leader, 3.3.5a's), raid, raid leader, guild, officer. Never a channel's, a raid warning, a
// battleground's, AFK or DND.
[[nodiscard]] bool reads_commands(ChatType type) noexcept;

// A line for clients (SMSG_MESSAGECHAT, or SMSG_GM_MESSAGECHAT when `gm_name` is given and the version has it).
struct ChatLine
{
    ChatType type = ChatType::CHAT_MSG_SAY;
    std::uint32_t language = 0;
    std::uint64_t sender = 0;
    std::string_view channel; // CHANNEL only
    std::uint64_t target = 0; // 2.4.3 and later
    std::string_view text;
    std::uint8_t tag = 0;     // chat_tag bits
    std::string_view gm_name; // a GM's line with its name (2.4.3 and later); empty: none
};
struct ChatPacket
{
    Opcode opcode = Opcode::SMSG_MESSAGECHAT;
    std::vector<std::uint8_t> body;
};
// Fails for a text with a zero in it, a type not written here, an add-on's message past max_addon_text().
[[nodiscard]] cm::expected<ChatPacket, std::string> write_chat_line(ChatLine const& line);
// A test's client: the line as written (its GM name in `gm_name` when `opcode` is SMSG_GM_MESSAGECHAT).
struct ChatRead
{
    ChatType type = ChatType::CHAT_MSG_SAY;
    std::uint32_t language = 0;
    std::uint64_t sender = 0;
    std::string channel;
    std::uint64_t target = 0;
    std::string text;
    std::uint8_t tag = 0;
    std::string gm_name;
};
[[nodiscard]] cm::expected<ChatRead, std::string> read_chat_line(Opcode opcode, std::span<const std::uint8_t> body);

[[nodiscard]] std::vector<std::uint8_t> write_chat_player_not_found(std::string_view name);
[[nodiscard]] cm::expected<std::string, std::string> read_chat_player_not_found(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_chat_restricted(ChatRestriction kind);
// Why a line was refused, in each version: SMSG_CHAT_RESTRICTED, or in 1.12.1, which would say the same of all,
// SMSG_NOTIFICATION with a text of ours.
[[nodiscard]] ChatPacket write_chat_refusal(ChatRestriction kind);
[[nodiscard]] cm::expected<ChatRestriction, std::string> read_chat_restricted(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_chat_not_in_party(ChatType said);
[[nodiscard]] cm::expected<ChatType, std::string> read_chat_not_in_party(std::span<const std::uint8_t> body); // a test's client
[[nodiscard]] std::vector<std::uint8_t> write_notification(std::string_view text);
[[nodiscard]] cm::expected<std::string, std::string> read_notification(std::span<const std::uint8_t> body);

struct TextEmoteSent
{
    std::uint32_t text_emote = 0;
    std::uint32_t sound = 0xFFFFFFFF;
    std::uint64_t target = 0;
};
[[nodiscard]] cm::expected<TextEmoteSent, std::string> read_text_emote(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_text_emote_request(TextEmoteSent const& sent); // a test's client

struct TextEmoteLine
{
    std::uint64_t sender = 0;
    std::uint32_t text_emote = 0;
    std::uint32_t sound = 0xFFFFFFFF;
    std::string target_name; // empty: none
};
[[nodiscard]] std::vector<std::uint8_t> write_text_emote(TextEmoteLine const& line);
[[nodiscard]] cm::expected<TextEmoteLine, std::string> read_text_emote_line(std::span<const std::uint8_t> body);

[[nodiscard]] cm::expected<std::uint32_t, std::string> read_emote(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_emote_request(std::uint32_t emote); // a test's client
struct EmotePlayed
{
    std::uint32_t emote = 0;
    std::uint64_t unit = 0;
};
[[nodiscard]] std::vector<std::uint8_t> write_emote(EmotePlayed const& played);
[[nodiscard]] cm::expected<EmotePlayed, std::string> read_emote_played(std::span<const std::uint8_t> body);

[[nodiscard]] cm::expected<std::uint32_t, std::string> read_stand_state(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_stand_state_request(std::uint32_t state); // a test's client

} // namespace cm::client
