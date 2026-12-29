// SPDX-License-Identifier: MIT
// What talents, sets and auras change of one's spells: more or less of a value (flat), or a part of it (percent), for the
// spells of one's family that have a given bit.
//
// The client works its own numbers out of these totals (SMSG_SET_FLAT_SPELL_MODIFIER, SMSG_SET_PCT_SPELL_MODIFIER: a bit, an
// operation, the total). So they are kept as it keeps them, and summed as it sums them: a bar that ends before the spell
// does, or after, comes from a sum done otherwise.
#pragma once

#include "game/spells/Attributes.h"
#include "gamedata/Spells.h"

#include <cm/link/Expansion.h>

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace cm::spells
{

// What is changed. The numbers are the clients'.
enum class Op : std::uint8_t
{
    damage = 0,
    duration = 1,
    threat = 2,
    effect_1 = 3,
    charges = 4,
    range = 5,
    radius = 6,
    critical_chance = 7,
    every_effect = 8,
    not_pushed_back = 9,
    cast_time = 10,
    recovery = 11,
    effect_2 = 12,
    ignored_armour = 13,
    cost = 14,
    critical_damage = 15,
    resisted = 16,
    jumps = 17,
    chance = 18,
    period = 19,
    each_jump = 20,
    global_recovery = 21,
    periodic_damage = 22,
    effect_3 = 23,
    bonus_damage = 24,
    value_factor = 27,
    dispelled = 28,
};

// How many bits a family has, and how many operations the client keeps: past them it would write out of its table.
[[nodiscard]] constexpr std::uint8_t modifier_bits(link::Expansion version) noexcept
{
    return version >= link::Expansion::wotlk ? 96 : 64;
}
[[nodiscard]] constexpr std::uint8_t modifier_ops(link::Expansion version) noexcept
{
    return version >= link::Expansion::tbc ? 31 : 29;
}

using ClassMask = std::array<std::uint32_t, 3>;

class Modifiers
{
public:
    // The family of one's class (SpellClassSet of ChrClasses): spells of another are never changed.
    explicit Modifiers(std::uint8_t family = 0) noexcept : m_family{family} {}

    struct Total // what the client is told of
    {
        std::uint8_t bit = 0;
        std::uint8_t op = 0;
        bool percent = false;
        std::int32_t value = 0;

        friend bool operator==(Total const&, Total const&) = default;
    };

    // One modifier comes, or goes (the same with the amount negated): each bit of its mask, with what it comes to now.
    // Bits and operations the version's client has not are left out.
    std::vector<Total> add(link::Expansion version, Op op, bool percent, ClassMask const& mask, std::int32_t amount);
    [[nodiscard]] std::span<const Total> totals() const noexcept { return m_totals; } // none is 0

    struct Sum
    {
        std::int32_t flat = 0;
        std::int32_t percent = 100; // never below 0

        [[nodiscard]] constexpr bool nothing() const noexcept { return flat == 0 && percent == 100; }
    };
    // A modifier counts once for each bit it shares with the spell.
    [[nodiscard]] Sum sum(gamedata::Spell const& spell, Op op) const noexcept;

    // (value + flat) × percent, towards 0.
    [[nodiscard]] std::int32_t apply(gamedata::Spell const& spell, Op op, std::int32_t value) const noexcept;
    [[nodiscard]] double apply(gamedata::Spell const& spell, Op op, double value) const noexcept;

private:
    std::vector<Total> m_totals; // in no order: a few dozen at most
    std::uint8_t m_family = 0;
};

} // namespace cm::spells
