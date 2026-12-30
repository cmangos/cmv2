// SPDX-License-Identifier: MIT
// What becomes of a strike. One roll over a table: the chances one after the other, in a fixed order, whatever is left being a plain
// strike. When they fill it, the last ones are pushed out: one that is always missed, dodged, parried or blocked is never struck critically.
//
//     missed, dodged, parried, glancing, blocked, critical, crushing, and the rest
//
// The order is the official one: each of 2,700,000 strikes (2.4.x and 3.x, a hundred of 1.12.1) says, in its flags, which chances were looked at
// before it was settled. A dodged one never had its parry looked at, a glancing one never its block, a critical one had both.
//
// An ability has two rolls: this table without glancing, critical nor crushing, then critical_chance() by itself. A part blocked: block_chance(),
// by itself too.
//
// The level counts through the skills: 5 points a level. `gap` below is the target's defense less the skill of the weapon.
//   against a creature (measured in 3.x, creature against creature, up to ten levels apart, 500,000 strikes; 2.4.3 the same as far as seen, one level):
//     missed   5 % + 0.1 a point; beyond 10 points, 5 % + 0.2 a point: 5, 5.5, 6, 8, 9, 10
//     dodged   + 0.1 a point
//     parried  + 0.1 a point; beyond 10, 0.6 a point: 5, 5.5, 6, 14, 17, 20
//     blocked  + 0.1 a point, never above its own chance
//     critical - 0.2 a point, + 0.04 a point the other way
//   against a player or who it controls: 0.04 a point, for each
//   glancing   who a player controls, on a creature: 6 % + 1.2 a point: 6, 12, 18, 24 %; from 20 points on, 10 % + 2 a point: 50 %. In 1.12.1, 10 % + 2 a point
//   crushing   a creature 20 points above (15 before 3.3.5a), 2 % a point less 15
// Compared to the strikes of 50 official characters whose own chances are known, struck 210,000 times by creatures from 60 levels under to 5 above, all
// comes within 0.1 %: missed 9.27 for 9.21 seen, dodged 16.60 for 16.53, parried 13.94 for 13.95, blocked 40.28 for 40.25, critical 4.90 for 4.82.
// Supposed: 1.12.1 as 2.4.3, but for the glancing ones; and before 3.3.5a, the hit of the equipment counts for 0.2 less a point beyond 10.
#pragma once

#include <cm/link/Expansion.h>

#include <array>
#include <cstdint>

namespace cm::combat
{

using link::Expansion;

enum class Outcome : std::uint8_t // in the order of the table
{
    missed,
    dodged,
    parried,
    glancing,
    blocked,
    critical,
    crushing,
    plain,
};
inline constexpr std::size_t outcome_count = 8;

enum class Blow : std::uint8_t
{
    weapon,  // by itself, at each swing
    ability, // of a spell that strikes with a weapon in hand
    ranged,  // a shot, by itself or not: an ability too, that is neither dodged nor parried
};

// Percents, all of them; the skills in points.
struct Striker
{
    std::int32_t level = 1;
    std::int32_t skill = 5;     // with this weapon, all counted; a creature: 5 a level. Against a player: a player's full skill for its level, at least
    float hit = 0;              // of its equipment and talents
    float critical = 0;
    std::int32_t expertise = 0; // points, since 2.4.3: a quarter of a percent each
    bool of_a_player = false;   // it is one, or one controls it
    bool two_weapons = false;
    bool spell_caster = false;  // priest, mage, warlock: they glance more, in 1.12.1
};

struct Target
{
    std::int32_t level = 1; // as the striker sees it: a raid boss is three above
    std::int32_t defense = 5;
    float dodge = 0; // its own chances, before any skill is compared (stats::Chance::value). 5 for a creature
    float parry = 0; // 0: it cannot
    float block = 0;
    float missed = 0;         // more to be missed
    float critical_taken = 0; // more to be struck so; below 0: resilience
    bool of_a_player = false;
    bool player = false;   // one itself: it does not dodge what comes from behind
    bool behind = false;   // the striker is behind it: more than a quarter of a turn from where it looks
    bool helpless = false; // stunned, asleep, casting: neither dodge, nor parry, nor block
    bool seated = false;   // a player sitting: whatever is not missed is critical
    // 3.3.5a: what the points of defense of a player's ratings add to its chance to be missed is worth less and less.
    std::int32_t rated_defense = 0;
    float missed_most = 0;  // 16 for warriors, paladins and death knights; 0: they add as the others
    float diminishing = 0;  // of its class
};

struct Table
{
    std::array<double, outcome_count - 1> chances{}; // percents, by Outcome

    [[nodiscard]] double operator[](Outcome outcome) const noexcept { return chances[static_cast<std::size_t>(outcome)]; }
    // `roll`: from 0 to 1, 1 left out.
    [[nodiscard]] Outcome at(double roll) const noexcept;
    // How often it comes, once those before it have taken their place.
    [[nodiscard]] double share(Outcome outcome) const noexcept;
    // Which of the chances to dodge (1), to parry (2) and to block (4) were looked at before this outcome: the client is told (strike_flag::table_dodge...).
    [[nodiscard]] std::uint8_t looked_at(Outcome outcome) const noexcept;
};

[[nodiscard]] Table table(Expansion version, Blow blow, Striker const& striker, Target const& target) noexcept;

// The same chances, alone.
[[nodiscard]] double critical_chance(Striker const& striker, Target const& target) noexcept;
[[nodiscard]] double block_chance(Striker const& striker, Target const& target) noexcept;

} // namespace cm::combat
