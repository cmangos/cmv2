// SPDX-License-Identifier: MIT
// What a player gains, and what it has left, beside its fields:
//
//   SMSG_LEVELUP_INFO   u32 level, u32 health won, 5 (3.3.5a: 7) x u32 of each power won, 5 x u32 of each attribute won
//   SMSG_LOG_XPGAIN     u64 the victim (0: none), u32 all of it, u8 0: by a kill, 1: not; by a kill: u32 what it is without the rest, f32 the
//                       part of its group; since 2.4.3 u8 1: with a friend it brought
//   SMSG_POWER_UPDATE   3.3.5a: packed GUID, u8 which power, u32 what it has now
//   SMSG_SPELLHEALLOG      packed GUID healed, packed GUID who healed, u32 spell, u32 amount, 3.3.5a: u32 too much, u32 absorbed;
//                          u8 critical, since 2.4.3 u8 0
//   SMSG_SPELLENERGIZELOG  packed GUID, packed GUID, u32 spell, u32 which power, u32 amount
//   SMSG_PERIODICAURALOG   packed GUID of whom it is on, packed GUID of who put it, u32 spell, u32 count, each: u32 kind of aura, then
//                            3, 89: Combat.h
//                            8, 20: u32 healed, 3.3.5a: u32 too much, u32 absorbed, u8 critical
//                            21, 24: u32 which power, u32 amount
//
// For who sends them: a power past 4 makes 2.4.3's client fall. The amounts are as the fields count them: rage in tenths. 3.3.5a's client counts its own power by itself, and does not believe its field when it falls: SMSG_POWER_UPDATE says it.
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
struct ExperienceGain
{
    std::uint64_t victim = 0;
    std::uint32_t total = 0;
    bool by_a_kill = true;
    std::uint32_t without_rest = 0; // of a kill
    float group = 1;                // of a kill
};
[[nodiscard]] std::vector<std::uint8_t> write_experience_gain(ExperienceGain const& gain);
struct Discovery // of a place
{
    std::uint32_t area = 0; // its number in the client's AreaTable: one it does not have is not shown
    std::uint32_t experience = 0;
};
// SMSG_EXPLORATION_EXPERIENCE: "Discovered: Goldshire", then what it earned if it did. Only what is said: the map, the experience are in the fields.
[[nodiscard]] std::vector<std::uint8_t> write_discovery(Discovery const& found);
struct Gain // of health or of a power, by a spell
{
    std::uint64_t target = 0;
    std::uint64_t caster = 0;
    std::uint32_t spell = 0;
    std::uint32_t amount = 0;
    std::uint32_t too_much = 0; // of the amount, a heal's: 3.3.5a
};
[[nodiscard]] std::vector<std::uint8_t> write_heal_log(Gain const& heal, bool critical);
[[nodiscard]] std::vector<std::uint8_t> write_energize_log(Gain const& gain, std::uint8_t power);
// `aura`: 8 or 20.
[[nodiscard]] std::vector<std::uint8_t> write_periodic_heal_log(Gain const& heal, std::uint32_t aura, bool critical = false);
// `aura`: 21 or 24.
[[nodiscard]] std::vector<std::uint8_t> write_periodic_energize_log(Gain const& gain, std::uint32_t aura, std::uint8_t power);
[[nodiscard]] std::vector<std::uint8_t> write_power_update(std::uint64_t unit, std::uint8_t power, std::uint32_t value);

} // namespace cm::client
