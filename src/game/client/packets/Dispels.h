// SPDX-License-Identifier: MIT
// Auras taken away by a spell, or stolen, and what an immunity stopped, as the clients are told.
//
//   SMSG_SPELLDISPELLOG        packed GUID whom, packed GUID who, since 2.4.3: u32 the spell that takes them, u8 not read; u32 count,
//                              each: u32 the spell of the aura, since 2.4.3: u8 it harmed
//   SMSG_SPELLSTEALLOG         the same
//   SMSG_DISPEL_FAILED         u64 who, u64 whom, since 2.4.3: u32 the spell that takes them; then to the end, each: u32 the spell of the aura
//   SMSG_SPELLORDAMAGE_IMMUNE  u64 who, u64 whom, u32 spell, u8 a tick of an aura
//
// For who sends them:
//   - An aura is named once, whatever it lost of its stacks: two of them for two auras alike, of two casters. One packet for each effect of the spell.
//   - The auras that went, then those that stayed: 313 official pairs of 313, side by side.
//   - Never an empty one: 1.12.1 reads a GUID all the same.
//   - 1.12.1 reads SMSG_DISPEL_FAILED until its very end: a byte too many and it never comes out of it.
//   - SMSG_SPELLORDAMAGE_IMMUNE is for a tick, a shield that strikes back, and a spell that SMSG_SPELL_GO said to land and that finds its target
//     immune. What is stopped when it leaves is in SMSG_SPELL_GO.
#pragma once

#include <cm/bytes/Expected.h>

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace cm::client
{

struct Dispelled // or stolen
{
    std::uint64_t target = 0;
    std::uint64_t caster = 0;
    std::uint32_t spell = 0;
    struct One
    {
        std::uint32_t spell = 0;
        bool harmful = false;

        friend bool operator==(One const&, One const&) = default;
    };
    std::vector<One> auras{}; // one at least

    friend bool operator==(Dispelled const&, Dispelled const&) = default;
};
[[nodiscard]] std::vector<std::uint8_t> write_dispelled(Dispelled const& dispelled);

struct NotDispelled
{
    std::uint64_t caster = 0;
    std::uint64_t target = 0;
    std::uint32_t spell = 0;
    std::vector<std::uint32_t> auras{};

    friend bool operator==(NotDispelled const&, NotDispelled const&) = default;
};
[[nodiscard]] std::vector<std::uint8_t> write_not_dispelled(NotDispelled const& failed);

struct Immune
{
    std::uint64_t caster = 0;
    std::uint64_t target = 0;
    std::uint32_t spell = 0;
    bool tick = false;

    friend bool operator==(Immune const&, Immune const&) = default;
};
[[nodiscard]] std::vector<std::uint8_t> write_immune(Immune const& immune);

// --- The tests ---

[[nodiscard]] cm::expected<Dispelled, std::string> read_dispelled(std::span<const std::uint8_t> body);
[[nodiscard]] cm::expected<NotDispelled, std::string> read_not_dispelled(std::span<const std::uint8_t> body);
[[nodiscard]] cm::expected<Immune, std::string> read_immune(std::span<const std::uint8_t> body);

} // namespace cm::client
