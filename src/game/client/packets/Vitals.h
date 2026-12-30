// SPDX-License-Identifier: MIT
// What a player gains, and what it has left, beside its fields:
//
//   SMSG_LEVELUP_INFO   u32 level, u32 health won, 5 (3.3.5a: 7) x u32 of each power won, 5 x u32 of each attribute won
//   SMSG_POWER_UPDATE   3.3.5a: packed GUID, u8 which power, u32 what it has now
//
// For who sends them: 3.3.5a's client counts its own power by itself, and does not believe its field when it falls: SMSG_POWER_UPDATE says it.
#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace cm::client
{

struct LevelUp
{
    std::uint32_t level = 0;
    std::uint32_t health = 0;
    std::array<std::uint32_t, 7> powers{};
    std::array<std::uint32_t, 5> attributes{};
};
[[nodiscard]] std::vector<std::uint8_t> write_level_up(LevelUp const& won);
[[nodiscard]] std::vector<std::uint8_t> write_power_update(std::uint64_t unit, std::uint8_t power, std::uint32_t value);

} // namespace cm::client
