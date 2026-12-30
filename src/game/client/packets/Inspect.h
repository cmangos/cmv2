// SPDX-License-Identifier: MIT
// To look at another player closely. An answer names whom it is about: the client drops any other than the last it asked for.
//
//   CMSG_INSPECT                  u64 GUID; 3.3.5a's own too. In 1.12.1 nothing answers it: its client reads what others wear in their fields, and
//                                 their talents nowhere
//   SMSG_INSPECT_TALENT           2.4.3: packed GUID, u32 size, a bit for each rank of each talent of its class, in the order of its trees. What it
//                                 wears is in its fields
//   SMSG_INSPECT_RESULTS          3.3.5a: packed GUID; its talents as SMSG_TALENT_UPDATE has them, without the first byte; what it wears
//   SMSG_INSPECT_RESULTS_UPDATE   3.3.5a: packed GUID, what it wears: it changed since
//     what it wears:                u32 slots, a bit each, then for each: u32 item, u16 enchantments, a bit each, then a u16 for each of these;
//                                   u16 random property, packed GUID of who made it, u32 what its suffix is worth. Nothing else tells its gems
//   MSG_INSPECT_HONOR_STATS       u64 GUID, once for each player looked at. The answer: the GUID, then
//     1.12.1    u8 the best rank, u16 kills, u16 dishonourable ones: today, yesterday, last week, this week; u32 kills, u32 dishonourable ones, of its
//               life; u32 honour: yesterday, last week, this week; u32 its standing last week, u8 its way to the next rank
//     2.4.3+    u8 the best rank, u16 kills today, u16 yesterday, u32 honour today, u32 yesterday, u32 kills of its life
//   MSG_INSPECT_ARENA_TEAMS       2.4.3+: u64 GUID. An answer for each team: none for who has none
//   CMSG_QUERY_INSPECT_ACHIEVEMENTS, SMSG_RESPOND_INSPECT_ACHIEVEMENTS   3.3.5a: packed GUID; the answer: the same, then as SMSG_ALL_ACHIEVEMENT_DATA
#pragma once

#include "game/client/packets/World.h"

#include <cm/bytes/Expected.h>

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace cm::client
{

// CMSG_INSPECT, MSG_INSPECT_HONOR_STATS.
[[nodiscard]] cm::expected<std::uint64_t, std::string> read_inspect(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_inspect(std::uint64_t guid); // a test's client

// 2.4.3. No bit: its client shows no talent.
[[nodiscard]] std::vector<std::uint8_t> write_inspect_talents(std::uint64_t guid, std::span<const std::uint8_t> bits);

struct InspectedItem
{
    std::uint8_t slot = 0; // 0 to 18
    std::uint32_t entry = 0;
    std::array<std::uint16_t, 12> enchantments{};
    std::uint16_t random_property = 0;
    std::uint64_t creator = 0;
    std::uint32_t suffix_factor = 0;

    friend bool operator==(InspectedItem const&, InspectedItem const&) = default;
};
// 3.3.5a. `worn` in the order of the slots, one a slot. An error for talents its client could not hold, or another order.
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_inspect_results(
    std::uint64_t guid, std::uint32_t points, std::uint8_t active, std::span<const TalentSpec> specs, std::span<const InspectedItem> worn);
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_inspect_worn(std::uint64_t guid, std::span<const InspectedItem> worn);

// Nobody has any honour yet.
[[nodiscard]] std::vector<std::uint8_t> write_inspect_no_honour(std::uint64_t guid);

// 3.3.5a.
[[nodiscard]] cm::expected<std::uint64_t, std::string> read_inspect_achievements(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_inspect_no_achievements(std::uint64_t guid);

// --- The tests' client ---

struct Inspected
{
    std::uint64_t guid = 0;
    std::uint32_t points = 0;
    std::uint8_t active = 0;
    std::vector<TalentSpec> specs;
    std::vector<InspectedItem> worn;
};
[[nodiscard]] cm::expected<Inspected, std::string> read_inspect_results(std::span<const std::uint8_t> body);
[[nodiscard]] cm::expected<Inspected, std::string> read_inspect_worn(std::span<const std::uint8_t> body);

} // namespace cm::client
