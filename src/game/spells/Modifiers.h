// SPDX-License-Identifier: MIT
// What talents, sets and auras change of one's spells: more or less of a value (flat), or a part of it (percent), for the
// spells of one's family that have a given bit.
//
// The client works its own numbers out of these totals (SMSG_SET_FLAT_SPELL_MODIFIER, SMSG_SET_PCT_SPELL_MODIFIER: a bit, an
// operation, the total). So they are kept as it keeps them, and summed as it sums them: a bar that ends before the spell
// does, or after, comes from a sum done otherwise.
//
// A spell and a modifier may share two bits. The client then counts it twice, and so it is here for what the client works out.
// What the server alone works out (the chance to hit, the critical strikes) counts a modifier once, as its text says it.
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

// What is changed. The numbers are the clients'. Four of them are not the same thing in 1.12.1, which goes by what an aura does
// where the others go by the place of the effect: amount_ops() of Formulas.h knows.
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

    attack_power = 3, // these four in 1.12.1
    speed = 12,
    melee_haste = 23,
    casting_speed = 24,
};

// Whether the client works this one out itself, for its bar, its costs or its texts.
[[nodiscard]] constexpr bool client_counts(link::Expansion version, Op op) noexcept
{
    switch (static_cast<std::uint8_t>(op))
    {
    case 0: case 1: case 2: case 3: case 5: case 6: case 8: case 10: case 11: case 12: case 14: case 17: case 18: case 19: case 21: case 22: case 23: case 27:
        return true;
    case 4:
    case 24: return version < link::Expansion::tbc;
    default: return false;
    }
}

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

// Whether something of a class is for this spell: one family, and a bit in common. For the modifiers, and for all the other auras that choose
// their spells so (ClassMasks::aims_at).
[[nodiscard]] constexpr bool is_aimed_at(std::uint8_t family, ClassMask const& mask, gamedata::Spell const& spell) noexcept
{
    return family != 0 && family == spell.spell_class_set &&
           ((mask[0] & spell.spell_class_mask[0]) | (mask[1] & spell.spell_class_mask[1]) | (mask[2] & spell.spell_class_mask[2])) != 0;
}

class Modifiers
{
public:
    // The family of one's class (SpellClassSet of ChrClasses): spells of another are never changed.
    explicit Modifiers(link::Expansion version = link::Expansion::classic, std::uint8_t family = 0) noexcept : m_version{version}, m_family{family} {}
    [[nodiscard]] link::Expansion version() const noexcept { return m_version; }

    struct Total // what the client is told of
    {
        std::uint8_t bit = 0;
        std::uint8_t op = 0;
        bool percent = false;
        std::int32_t value = 0;

        friend bool operator==(Total const&, Total const&) = default;
    };

    // One modifier comes, or goes (the same with the amount negated): each bit of its mask, with what it comes to now.
    // Bits and operations the version's client has not are left out. The client is told of them all, even of those it does nothing with.
    // `counted`: the number of the aura that gives it, when it has charges that casts spend (Charges.h); they grow with time.
    std::vector<Total> add(Op op, bool percent, ClassMask const& mask, std::int32_t amount, std::uint32_t counted = 0);
    [[nodiscard]] std::span<const Total> totals() const noexcept { return m_totals; } // none is 0

    struct Sum
    {
        std::int32_t flat = 0;
        std::int32_t percent = 100; // never below 0

        [[nodiscard]] constexpr bool nothing() const noexcept { return flat == 0 && percent == 100; }
    };
    // A modifier counts once for each bit it shares with the spell, or once in all: client_counts().
    [[nodiscard]] Sum sum(gamedata::Spell const& spell, Op op) const noexcept;

    // Which of the `counted` ones changed this value of the spell, the oldest first. Of a cost or a time, those that are needed to bring it down to nothing,
    // the talents counted before them.
    [[nodiscard]] std::vector<std::uint32_t> counted(gamedata::Spell const& spell, Op op, std::int32_t value) const;
    [[nodiscard]] bool counts_some() const noexcept { return !m_counted.empty(); }
    [[nodiscard]] Modifiers without(std::uint32_t counted) const;

    // (value + flat) × percent, towards 0.
    [[nodiscard]] std::int32_t apply(gamedata::Spell const& spell, Op op, std::int32_t value) const noexcept;
    [[nodiscard]] double apply(gamedata::Spell const& spell, Op op, double value) const noexcept;

private:
    struct Whole // the modifiers that count once, those of one mask together
    {
        std::uint8_t op = 0;
        bool percent = false;
        ClassMask mask{};
        std::int32_t value = 0;
    };

    struct Counted // nearly always none
    {
        std::uint32_t aura = 0;
        Op op{};
        bool percent = false;
        ClassMask mask{};
        std::int32_t value = 0;
    };
    struct Whole64
    {
        std::int64_t flat = 0;
        std::int64_t percent = 100; // as it comes, below 0 too
    };
    [[nodiscard]] bool is_for(gamedata::Spell const& spell) const noexcept;
    [[nodiscard]] Whole64 summed(gamedata::Spell const& spell, Op op) const noexcept;

    std::vector<Total> m_totals; // in no order: a few dozen at most
    std::vector<Counted> m_counted;
    std::vector<Whole> m_whole;
    link::Expansion m_version;
    std::uint8_t m_family = 0;
};

} // namespace cm::spells
