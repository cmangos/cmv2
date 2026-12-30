// SPDX-License-Identifier: MIT
// Entering and leaving the world:
//
//   CMSG_PLAYER_LOGIN          u64 guid
//   SMSG_LOGIN_VERIFY_WORLD    u32 map, f32 x, y, z, orientation
//   SMSG_ACCOUNT_DATA_TIMES    here with nothing kept (AccountData.h): zeros; 3.3.5a: the character's own slots, their times 0
//   SMSG_LOGIN_SETTIMESPEED    u32 packed time (minute, hour, weekday, day - 1, month - 1, year - 2000), f32 game
//                              minutes per real second, 3.3.5a: u32 0
//   SMSG_TUTORIAL_FLAGS        the tutorials seen, as bits (32 bytes)
//   SMSG_INITIAL_SPELLS        u8 0, u16 count, count × (u16 spell, 3.3.5a: u32; u16 0), u16 cooldowns (none)
//   SMSG_ACTION_BUTTONS        3.3.5a: u8 0 (the bar of an arrival; 1: of a change of talents; 2: emptied, nothing
//                              after); the action bar, every button (120 in 1.12.1, 132 in 2.4.3, 144 in 3.3.5a): u32
//                              action | type << 24 (empty: 0)
//   SMSG_TALENT_UPDATE         3.3.5a: u8 0 (the player's; 1: its pet's, not written here), u32 points left, u8 specs, u8 the
//                              one in use, each: u8 count, count × (u32 talent, u8 rank from 0), u8 6, 6 × u16 glyph.
//                              Without it, the window of the talents is empty; again after each talent learned: the client
//                              changes nothing by itself
//   SMSG_ALL_ACHIEVEMENT_DATA  3.3.5a: the achievements, then the criteria, each list ended by 0xFFFFFFFF: without an end,
//                              the client never comes back; without the packet, its button does nothing. Once per login
//   CMSG_SET_ACTION_BUTTON     u8 button, u32 action | type << 24 (0: the button emptied): the same in the three versions
//                              (types 0, 0x40, 0x41 and 0x80 only, 3.3.5a: 0x20 too)
//   CMSG_SET_ACTIONBAR_TOGGLES u8, a bit for each of the 4 extra bars shown (never above 0x0F). The client
//                              does not change its own copy: it waits for PLAYER_FIELD_BYTES (byte 2). It also sends 0
//                              at the character screen, right after SMSG_LOGOUT_COMPLETE: not its player's choice
//   SMSG_LOGOUT_RESPONSE       u32 reason (0: ok), u8 instant
//   SMSG_LOGOUT_COMPLETE       empty: the client leaves the world, back to the character screen
//   CMSG_NAME_QUERY            u64 guid; SMSG_NAME_QUERY_RESPONSE u64 guid, name (NUL-terminated), realm name (empty),
//                              u32 race, u32 gender, u32 class, since 2.4.3 u8 declined names (0: none; 1: the 5
//                              names follow, NUL-terminated); 3.3.5a: packed GUID, u8 0, name, realm name, u8 race, u8
//                              gender, u8 class, u8 declined names; an unknown one: packed GUID, u8 1, nothing more.
//                              Before it, an unknown GUID: an empty name and zeros. The client then drops what waited for it (a chat line), and
//                              takes a friend or an ignore off its list by itself: only said of a character that is
//                              really gone, never of one that cannot be read now. Left unanswered, a contact's name stops
//                              its list for the whole session
//
// SMSG_INITIAL_SPELLS and SMSG_ACTION_BUTTONS must come before the player's creation, at each entry and each change of map:
// the client only stores them, and reads them once, when the player is made. A size that is not the version's is dropped
// without a word for SMSG_LOGIN_SETTIMESPEED and SMSG_ACTION_BUTTONS. Written for the process's version.
#pragma once

#include <cm/bytes/Expected.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace cm::client
{

[[nodiscard]] cm::expected<std::uint64_t, std::string> read_player_login(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_player_login(std::uint64_t guid); // a test's client

struct WorldPosition
{
    std::uint32_t map = 0;
    float x = 0;
    float y = 0;
    float z = 0;
    float orientation = 0;
};

[[nodiscard]] std::vector<std::uint8_t> write_login_verify_world(WorldPosition const& position);
[[nodiscard]] cm::expected<WorldPosition, std::string> read_login_verify_world(std::span<const std::uint8_t> body);
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_account_data_times();
// The game time as the client packs it: the local time of the machine, as the official servers sent theirs.
[[nodiscard]] std::uint32_t packed_time(std::chrono::system_clock::time_point when);
[[nodiscard]] std::vector<std::uint8_t> write_login_set_time_speed(std::uint32_t packed, float minutes_per_second);
// `bits`: trailing zero bytes may be left out; padded or cut to 32 bytes.
[[nodiscard]] std::vector<std::uint8_t> write_tutorial_flags(std::span<const std::uint8_t> bits);
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_initial_spells(
    std::span<const std::uint32_t> spells);
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_empty_action_buttons();
// The buttons of the client's bar: 120 in 1.12.1, 132 in 2.4.3, 144 in 3.3.5a.
[[nodiscard]] std::size_t action_bar_size() noexcept;
// The most an action may be (its 24 bits; the type is the high byte).
inline constexpr std::uint32_t action_max = 0xFFFFFF;
// The types of action a client puts on a button (an equipment set: 3.3.5a).
namespace action_type
{
inline constexpr std::uint8_t spell = 0x00;
inline constexpr std::uint8_t equipment_set = 0x20;
inline constexpr std::uint8_t macro = 0x40;
inline constexpr std::uint8_t character_macro = 0x41; // one of the character's own macros
inline constexpr std::uint8_t item = 0x80;
} // namespace action_type
struct ActionButton
{
    std::uint8_t button = 0;
    std::uint32_t action = 0; // a spell, an item, a macro (24 bits)
    std::uint8_t type = 0;    // 0 spell, 64 macro, 128 item...
};
// Why the bar is told, a byte of 3.3.5a's.
enum class BarTold : std::uint8_t
{
    at_arrival = 0,
    other_talents = 1, // it went to its other set of them
};
// The buttons given; the others empty. Fails for a button past the client's bar.
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_action_buttons(
    std::span<const ActionButton> buttons, BarTold why = BarTold::at_arrival);
// 3.3.5a's, before it goes to its other set: the bar is empty, and its client says nothing of the spells that go meanwhile.
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_action_buttons_away();
// The talents and the glyphs of the player, 3.3.5a's (an error before it, and past what its client keeps: 2 specs, 255
// talents in each).
struct TalentRank
{
    std::uint32_t talent = 0; // Talent.dbc
    std::uint8_t rank = 0;    // from 0: the first one learned
};
struct TalentSpec
{
    std::vector<TalentRank> talents;
    std::array<std::uint16_t, 6> glyphs{}; // GlyphProperties.dbc; 0: none
};
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_talents(
    std::uint32_t points, std::uint8_t active, std::span<const TalentSpec> specs);
// No achievement and no criterion yet, 3.3.5a's (an error before it).
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_no_achievements();

// CMSG_SET_ACTION_BUTTON: action and type 0, the button emptied. An error for another size, a button past the version's
// bar, a type its client does not have, or the item 0.
[[nodiscard]] cm::expected<ActionButton, std::string> read_set_action_button(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_set_action_button(ActionButton const& button); // a test's client
// CMSG_SET_ACTIONBAR_TOGGLES: the mask of the extra bars shown. An error for another size, or a bit of no bar.
inline constexpr std::uint8_t all_action_bars = 0x0F;
[[nodiscard]] cm::expected<std::uint8_t, std::string> read_set_action_bar_toggles(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_logout_response(std::uint32_t reason, bool instant);

[[nodiscard]] cm::expected<std::uint64_t, std::string> read_name_query(std::span<const std::uint8_t> body);
struct NameAnswer
{
    std::uint64_t guid = 0;
    std::string name; // empty: unknown
    std::uint8_t race = 0;
    std::uint8_t gender = 0;
    std::uint8_t class_id = 0;
    std::vector<std::string> declined_names; // the 5 cases, or none (another count: none written)
};
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_name_query_response(NameAnswer const& answer);
[[nodiscard]] cm::expected<NameAnswer, std::string> read_name_query_response(std::span<const std::uint8_t> body);
// SMSG_INVALIDATE_PLAYER: u64 GUID. Its client forgets the name, and asks for it when it has to show it.
[[nodiscard]] std::vector<std::uint8_t> write_invalidate_player(std::uint64_t guid);

} // namespace cm::client
