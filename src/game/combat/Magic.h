// SPDX-License-Identifier: MIT
// What becomes of a spell of magic (Spell::defense_type 1). Those that strike with a weapon (2, 3) have the table of the weapons (Table.h), and
// those that help whom they are for never miss. Whether the target is immune, or sends the spell back, is asked of the world, before.
//
//   missed     4 %, 1 % a level of the target above its caster's, two at most; then 11 % each, 7 % when a player controls the target: 4, 5, 6, 17, 28 %.
//              Measured in 3.x (from 0 to 6 levels above, 90,000 spells of creatures). Never under 1 % before 3.3.5a.
//              1.12.1 and 2.4.3 call it "resisted" to the client, 3.3.5a "missed".
//   resisted   the target's resistance has an average share of the damage; what a spell loses is near that share, by steps: a tenth in 3.3.5a, a quarter
//              before. One without damage, or before 3.3.5a one with something else beside its damage, is resisted whole or not at all.
//     3.3.5a   resistance / (resistance + k), k growing with the level of the caster: 370 at 80, 480 at 83 (measured, 29,000 spells); and a creature above
//              its caster, 2 % a level, holy spells too (measured, 400,000 spells)
//     before   three quarters of resistance / (5 a level), 75 % at most; the same 2 %
//   critical   one roll by itself. Only who a player controls has any (measured: 600 in 480,000 for the others, all of them helpers of players)
#pragma once

#include "gamedata/Spells.h"

#include <cm/link/Expansion.h>

#include <cstdint>

namespace cm::combat
{

using link::Expansion;

struct MagicTarget
{
    std::int32_t level = 1; // as its caster sees it: a raid boss is three above
    std::int32_t resistance = 0; // to the school of the spell: of several schools, to the one it resists least
    bool holy = false;           // nobody has a resistance to it
    bool of_a_player = false;    // it is one, or one controls it
    float missed = 0;            // percent, more to be missed
};

// Percent. `hit`: of the equipment and the talents of its caster.
[[nodiscard]] double magic_miss_chance(Expansion version, std::int32_t caster_level, float hit, MagicTarget const& target) noexcept;

// The share of the damage resisted, on average: from 0 to 0.75. Under 0: a target weak to it takes that more.
// `penetration`: what the caster leaves out of the resistance (never bringing it under 0).
[[nodiscard]] double average_resisted(Expansion version, std::int32_t caster_level, std::int32_t penetration, MagicTarget const& target) noexcept;

// The share this one loses. `roll`: from 0 to 1, 1 left out. Before 3.3.5a never the whole: whole_resisted_chance() says it before.
[[nodiscard]] double resisted_share(Expansion version, double average, double roll) noexcept;

// Whether a spell is resisted whole or not at all.
[[nodiscard]] bool all_or_nothing(Expansion version, gamedata::Spell const& spell) noexcept;
// Percent, to be added to that to be missed: for one that is all or nothing, its average; for another, before 3.3.5a, the last step.
[[nodiscard]] double whole_resisted_chance(Expansion version, double average, bool all_or_nothing) noexcept;

struct MagicChances // percents
{
    double missed = 0;
    double resisted = 0;
};
enum class MagicOutcome : std::uint8_t
{
    landed,
    missed,
    resisted,
};
// What the client is told: before 3.3.5a, both are "resisted".
[[nodiscard]] MagicOutcome magic_outcome(Expansion version, MagicChances const& chances, double roll) noexcept;

// Percent. `critical`: of the caster, for the school; `taken`: more or less, of the target.
[[nodiscard]] double magic_critical_chance(bool caster_of_a_player, float critical, float taken) noexcept;

} // namespace cm::combat
