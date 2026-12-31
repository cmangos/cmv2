// SPDX-License-Identifier: MIT
// The friends that a spell is for, when it is for several: a party, a raid, those of one class in it. Which spell is for whom differs from a version to another, and
// its row says it. As the official servers do:
//
//   - from centre to centre, in three dimensions, not a hair more: neither the size of who casts nor that of the others is added
//   - around who casts, or around the unit it is cast on. In a raid, a party is one subgroup: of who casts, or of that unit
//   - never one that is dead. Nor one whose level is more than ten below that of the spell: the others have it all the same
//   - without a group, who casts has it, or the one unit it is cast on
//
// The world adds what it alone knows: who helps whom, the walls.
#pragma once

#include "gamedata/Spells.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace cm::spells
{

struct AllyRule
{
    enum class Around : std::uint8_t
    {
        nobody, // it is for no group
        caster,
        target, // the unit it is cast on
    };
    enum class Of : std::uint8_t
    {
        subgroup, // of the one it is around
        raid,
        class_in_raid, // the class of the one it is around
    };
    Around around = Around::nobody;
    Of of = Of::raid;
    bool most_wounded = false; // so many of them (Spell::max_targets), those who have the least health left

    explicit operator bool() const noexcept { return around != Around::nobody; }
    friend bool operator==(AllyRule const&, AllyRule const&) = default;
};
// Of one of its effects. Nobody, too, for an aura that is kept around someone, for what raises the dead, and when no row says how many it takes.
[[nodiscard]] AllyRule ally_rule(gamedata::Spell const& spell, std::size_t effect) noexcept;

struct Ally // one of the group, or who the spell is around
{
    float x = 0;
    float y = 0;
    float z = 0;
    std::uint8_t subgroup = 0;
    std::uint8_t class_id = 0;
    std::uint32_t level = 1;
    bool alive = true;
    double health = 1; // a part of all it may have
};
// `centre`: who it is around. `radius`: of the effect (Formulas.h). Both are of the same group.
[[nodiscard]] bool reaches(gamedata::Spell const& spell, AllyRule const& rule, Ally const& centre, Ally const& one, float radius) noexcept;

// Which of them have the least health left, `most` at most: their places in `all`, in order.
[[nodiscard]] std::vector<std::size_t> most_wounded(std::vector<Ally> const& all, std::size_t most);

} // namespace cm::spells
