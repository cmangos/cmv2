// SPDX-License-Identifier: MIT
// What the client is told around its arrival, and the answers to what it asks once in the world:
//
//   MSG_SET_DUNGEON_DIFFICULTY   u32 difficulty, u32 1, u32 in a group (0, 1)                        2.4.3+
//   SMSG_FEATURE_SYSTEM_STATUS   u8 2 (complaints), u8 0 (voice)                                       2.4.3+
//   SMSG_SET_REST_START          u32 0
//   SMSG_BINDPOINTUPDATE         f32 x, y, z, u32 map, u32 area: the home
//   SMSG_INSTANCE_DIFFICULTY     u32 difficulty; 3.3.5a: u32 whether it may change within (0)                2.4.3+
//   SMSG_SEND_UNLEARN_SPELLS     u32 0: at each entry, even so: the client keeps the last player's        2.4.3+
//   SMSG_INITIALIZE_FACTIONS     u32 count (64 in 1.12.1, 128 after), count × (u8 flags, u32 standing); never more:
//                                the client writes past its memory
//   SMSG_SET_FACTION_STANDING    [2.4.3+: f32 0, what a friend one was recruited by adds;] [3.3.5a: u8 whether a new rank is seen on the
//                                player;] u32 count, count × (u32 reputation index, i32 its new difference with where one begins): the client
//                                counts what was won, and says it of the first alone. It then changes its flags by itself, and tells nobody:
//                                listed; below -3000 at war, whoever forbids it; else a better rank makes peace
//   SMSG_SET_FACTION_ATWAR       u32 reputation index, u8 flags: the war alone is read
//   CMSG_SET_FACTION_ATWAR       u32 reputation index, u8 at war (0, 1): the client changes its own copy first; no
//                                answer
//   CMSG_SET_FACTION_INACTIVE    u32 reputation index, u8 inactive (0, 1); no answer
//   CMSG_SET_WATCHED_FACTION     u32 reputation index, 0xFFFFFFFF for none; the client waits for
//                                PLAYER_FIELD_WATCHED_FACTION_INDEX
//   SMSG_WEATHER                 u32 a number of the client's Weather table, f32 grade (0 to 1), u8 at once (else within ten seconds). 1.12.1 has no
//                                such table: u32 kind (0 fine, 1 rain, 2 snow, 3 sand), f32 grade, u32 sound, u8 at once. Up to 0.25 the sky
//                                darkens and nothing falls
//   SMSG_INIT_WORLD_STATES       u32 map, u32 zone, u32 area (2.4.3+), u16 count, count × (u32 id, u32 value)
//   SMSG_TIME_SYNC_REQ           u32 counter (the client answers CMSG_TIME_SYNC_RESP u32 counter, u32 its ms)   2.4.3+
//                                From 0 in each world; dropped before the player is created
//   CMSG_PLAYED_TIME             (3.3.5a: u8 show) → SMSG_PLAYED_TIME u32 total s, u32 this level s (3.3.5a: the same u8);
//                                3.3.5a asks it by itself at each entry, with a 0
//   CMSG_QUERY_TIME              → SMSG_QUERY_TIME_RESPONSE u32 Unix time, u32 seconds to the daily reset (2.4.3+)
//   MSG_QUERY_NEXT_MAIL_TIME     → f32 0 with unread mail, else -86400; u32 senders listed (0) (2.4.3+)
//   CMSG_ZONEUPDATE              u32 zone
//   CMSG_SET_ACTIVE_MOVER        u64 guid (no answer)
//   CMSG_REQUEST_RAID_INFO       → SMSG_RAID_INSTANCE_INFO u32 count (0: no instance bound)
//   CMSG_MEETINGSTONE_INFO       → SMSG_MEETINGSTONE_SETQUEUE u32 area, u8 what is said of it; no area and 5 (1.12.1) or 6 (2.4.3): it waits at
//                                no meeting stone, and nothing is said. Asked at each entry: without an answer the eye at the minimap
//                                stays as it was                                                             before 3.3.5a
//   CMSG_GMTICKET_GETTICKET      → SMSG_GMTICKET_GETTICKET u32 10 (no ticket), or u32 6, [3.3.5a: u32 its number,] its text, u8
//                                  category, f32 its age in days, f32 the oldest's age, f32 days since updated, u8 escalated,
//                                  u8 seen by a game master
//   CMSG_REALM_SPLIT             u32 → SMSG_REALM_SPLIT u32 the same, u32 0 (normal), "01/01/01"   2.4.3+
//
// Written for the process's version; called once per player and per question, never in a tick's loop.
#pragma once

#include <cm/bytes/Expected.h>

#include <chrono>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cm::client
{

[[nodiscard]] std::vector<std::uint8_t> write_set_dungeon_difficulty(std::uint32_t difficulty, bool in_group);
[[nodiscard]] std::vector<std::uint8_t> write_feature_system_status();
[[nodiscard]] std::vector<std::uint8_t> write_set_rest_start();
[[nodiscard]] std::vector<std::uint8_t> write_bind_point(float x, float y, float z, std::uint32_t map,
                                                         std::uint32_t area);
[[nodiscard]] std::vector<std::uint8_t> write_instance_difficulty(std::uint32_t difficulty);
[[nodiscard]] std::vector<std::uint8_t> write_send_unlearn_spells();

struct FactionStanding
{
    std::uint8_t flags = 0;
    std::int32_t standing = 0;
};
// `factions` by their reputation index; the rest of the version's count is zeros.
[[nodiscard]] std::vector<std::uint8_t> write_initialize_factions(std::span<const FactionStanding> factions);
struct FactionChange
{
    std::uint32_t index = 0;
    std::int32_t standing = 0;
};
// Never before the player is created, nor of a faction its client does not have: it would end.
[[nodiscard]] std::vector<std::uint8_t> write_faction_standing(std::span<const FactionChange> changes);
[[nodiscard]] std::vector<std::uint8_t> write_faction_at_war(std::uint32_t index, std::uint8_t flags);
// CMSG_SET_FACTION_ATWAR and CMSG_SET_FACTION_INACTIVE: a faction, by its index, and the state wanted. An error for another
// size, or a state neither 0 nor 1.
struct FactionChoice
{
    std::uint32_t index = 0;
    bool on = false;
};
[[nodiscard]] cm::expected<FactionChoice, std::string> read_faction_choice(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_faction_choice(FactionChoice const& choice); // a test's client
inline constexpr std::uint32_t no_watched_faction = 0xFFFFFFFF;
[[nodiscard]] cm::expected<std::uint32_t, std::string> read_set_watched_faction(std::span<const std::uint8_t> body);
enum class WeatherKind : std::uint8_t // as 1.12.1 says it
{
    fine,
    rain,
    snow,
    sand,
};
// A number of the Weather table of 3.3.5a, whatever the version.
[[nodiscard]] WeatherKind weather_kind(std::uint32_t state) noexcept; // fine: it has none of that number
[[nodiscard]] bool has_weather(std::uint32_t state) noexcept;         // the client of this version; 1.12.1 is given what is the nearest
inline constexpr std::uint32_t fine_weather = 1;
struct Weather
{
    std::uint32_t state = fine_weather;
    float grade = 0;

    friend bool operator==(Weather const&, Weather const&) = default;
};
// One that its client does not have: fine. A client begins each world with a fine weather.
[[nodiscard]] std::vector<std::uint8_t> write_weather(Weather const& weather, bool at_once);
// SMSG_TRIGGER_CINEMATIC: u32, a film of CinematicSequences. Before the player's creation, the client keeps it and plays
// it in place of the end of its loading screen.
[[nodiscard]] std::vector<std::uint8_t> write_trigger_cinematic(std::uint32_t sequence);
[[nodiscard]] std::vector<std::uint8_t> write_init_world_states(std::uint32_t map, std::uint32_t zone,
                                                                std::uint32_t area);
[[nodiscard]] std::vector<std::uint8_t> write_time_sync_request(std::uint32_t counter);
// CMSG_TIME_SYNC_RESP: the request's counter, and the client's clock (ms) when it handled it.
struct TimeSyncResponse
{
    std::uint32_t counter = 0;
    std::uint32_t client_ms = 0;
};
[[nodiscard]] cm::expected<TimeSyncResponse, std::string> read_time_sync_response(std::span<const std::uint8_t> body);
// The same, written as the client sends it (the tests).
[[nodiscard]] std::vector<std::uint8_t> write_time_sync_response(TimeSyncResponse const& response);

// CMSG_PLAYED_TIME: whether the client shows the answer in its chat (3.3.5a; always 1 before).
[[nodiscard]] cm::expected<bool, std::string> read_played_time(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_played_time(std::uint32_t total_s, std::uint32_t level_s, bool show);
// `until_reset`: seconds to the daily quests' reset.
[[nodiscard]] std::vector<std::uint8_t> write_query_time_response(std::chrono::system_clock::time_point now,
                                                                  std::uint32_t until_reset);
[[nodiscard]] std::vector<std::uint8_t> write_next_mail_time(bool unread);
[[nodiscard]] cm::expected<std::uint32_t, std::string> read_zone_update(std::span<const std::uint8_t> body);
[[nodiscard]] cm::expected<std::uint64_t, std::string> read_set_selection(std::span<const std::uint8_t> body); // its target; 0: none
[[nodiscard]] std::vector<std::uint8_t> write_set_selection(std::uint64_t guid); // the tests' client
[[nodiscard]] cm::expected<std::uint64_t, std::string> read_set_active_mover(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_raid_instance_info_none();
[[nodiscard]] std::vector<std::uint8_t> write_meeting_stone_none();

struct TicketShown
{
    std::uint32_t id = 0; // 3.3.5a's: not 0, its client would let nobody change or close it
    std::string text;
    std::uint8_t category = 0;
    float age_days = 0;
    float oldest_age_days = 0;
    float updated_days = 0;
    bool escalated = false;
    bool seen = false;
};
[[nodiscard]] std::vector<std::uint8_t> write_gm_ticket_none();
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_gm_ticket(TicketShown const& ticket);

[[nodiscard]] cm::expected<std::uint32_t, std::string> read_realm_split(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_realm_split(std::uint32_t asked);

} // namespace cm::client
