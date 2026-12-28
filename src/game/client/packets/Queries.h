// SPDX-License-Identifier: MIT
// The names of the creatures, as the official servers told them:
//
//   CMSG_CREATURE_QUERY            u32 entry, u64 GUID (what it stands for: 0 from the quest log)
//   SMSG_CREATURE_QUERY_RESPONSE   u32 entry, the name, 3 more names (empty: the plural, of one creature in thousands),
//                                  the line under it, the cursor over it (since 2.4.3), u32 type flags, u32 type, u32
//                                  family, u32 rank;
//                                  to 2.4.3: u32 0, u32 its spells as a pet (CreatureSpellData);
//                                  3.3.5a: 2 × u32 the creatures its death also counts for;
//                                  u32 its model (1.12.1), or 4 of them;
//                                  1.12.1: u8 civilian, u8 its people's leader;
//                                  since 2.4.3: f32 its health's multiplier, f32 its mana's, u8 its people's leader;
//                                  3.3.5a: 6 × u32 the quest items it has, u32 its CreatureMovementInfo
//                                  unknown: u32 entry | 0x80000000, nothing more
//
// The client asks once for each creature it does not know, and keeps the answer on its disk (Cache/WDB): always
// answer, the unknown one too.
#pragma once

#include <cm/bytes/Expected.h>

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace cm::client
{

struct CreatureQuery
{
    std::uint32_t entry = 0;
    std::uint64_t guid = 0;
};
[[nodiscard]] cm::expected<CreatureQuery, std::string> read_creature_query(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_creature_query(CreatureQuery const& query); // a test's client

// What the version's answer has no place for is not told.
struct CreatureAnswer
{
    std::uint32_t entry = 0;
    bool known = true; // false: nothing else is told
    std::string name;
    std::string subname;
    std::string icon;
    std::uint32_t type_flags = 0;
    std::uint32_t type = 0;
    std::uint32_t family = 0;
    std::uint32_t rank = 0;
    std::uint32_t pet_spells = 0;
    std::array<std::uint32_t, 2> kill_credits{};
    std::array<std::uint32_t, 4> displays{};
    float health_multiplier = 1;
    float power_multiplier = 1;
    bool civilian = false;
    bool racial_leader = false;
    std::array<std::uint32_t, 6> quest_items{};
    std::uint32_t movement_info = 0;

    friend bool operator==(CreatureAnswer const&, CreatureAnswer const&) = default;
};
// Fails for a name with a zero in it, or an entry past 31 bits (the unknown's mark). Its texts are cut to what the client
// holds (Texts.h).
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write_creature_query_response(
    CreatureAnswer const& answer);
[[nodiscard]] cm::expected<CreatureAnswer, std::string> read_creature_query_response(
    std::span<const std::uint8_t> body); // the tests

} // namespace cm::client
