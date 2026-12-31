// SPDX-License-Identifier: MIT
// What becomes of a spell of magic (Spell::defense_type 1). Those that strike with a weapon (2, 3) have the table of the weapons (Table.h), and
// those that help whom they are for never miss. Whether the target is immune, or sends the spell back, is asked of the world, before.
//
//   missed     4 %, 1 % a level of the target above its caster's, two at most; then 11 % each, 7 % when a player controls the target: 4, 5, 6, 17, 28 %.
//              Measured in 3.x (from 0 to 6 levels above, 138,000 spells of creatures). Never under 1 % before 3.3.5a.
//              1.12.1 and 2.4.3 call it "resisted" to the client, 3.3.5a "missed".
//   resisted   the target's resistance has an average share of the damage; what a spell loses is near that share, by steps: a tenth in 3.3.5a, a quarter
//              before.
//     3.3.5a   resistance / (resistance + k), k growing with the level of the caster: 370 at 80, 480 at 83 (measured, 29,000 spells); and a creature above
//              its caster, 2 % a level, holy spells too (measured, 400,000 spells)
//     before   three quarters of resistance / (5 a level), 75 % at most; the same 2 %
//   whole      whether a spell can be resisted whole, or lose a share, goes by what it does. "Something else" is any effect that is no damage, on whomever:
//              a slow, a knock back, a script, another spell; only an aura that does nothing by itself (4, 226) does not count.
//                                    3.3.5a: whole           a share   before: whole        a share
//                damage alone        never                   yes       the last quarter     yes
//                and something else  half the average        yes       the average          no
//                no damage           the average             -         the average          -
//              Measured in 3.x: 11 whole for 72,283 if by the average; 1,730 for 3,550; 1,050 for 1,190. In 2.x, shares: 1,304 of 37,997; none of 17,300.
//              Each tick has its own share, as a strike has. The 2 % a level never count for the whole (3.x, three levels above: 0.09 % of 47,000).
//              Supposed: the whole ones before 3.3.5a, and 1.12.1 as 2.4.3.
//   critical   one roll by itself. Only who a player controls has any (measured: 645 in 401,000 for the creatures that strike players)
#pragma once

#include "game/combat/Table.h"
#include "gamedata/Spells.h"

#include <cm/link/Expansion.h>

#include <array>
#include <cstdint>

namespace cm::combat
{

struct MagicCaster
{
    std::int32_t level = 1;
    float hit = 0;                // percent, of its equipment and its talents
    std::int32_t penetration = 0; // what it leaves out of the resistance, never bringing it under 0
    bool of_a_player = false;     // it is one, or one controls it
};

struct MagicTarget
{
    std::int32_t level = 1; // as its caster sees it: a raid boss is three above
    std::int32_t resistance = 0; // to the school of the spell: of several schools, to the one it resists least (see to_schools)
    bool holy = false;           // nobody has a resistance to it
    bool of_a_player = false;    // it is one, or one controls it
    float missed = 0;            // percent, more to be missed
    bool physical = false;       // so is the spell, among other schools or not: nothing of it is ever resisted
    float kind_resisted = 0;     // percent (see kind_resisted())
    float deflected = 0;         // percent, 3.3.5a: of what comes from the front
};

// Sets `resistance`, `holy` and `physical`. `schools`: those of the spell, a bit each; `resistances`: by school, the armour first.
void to_schools(MagicTarget& target, std::uint8_t schools, std::array<std::int32_t, 7> const& resistances) noexcept;

// Percent. `hit`: of the equipment and the talents of its caster.
[[nodiscard]] double magic_miss_chance(Expansion version, std::int32_t caster_level, float hit, MagicTarget const& target) noexcept;

// The share of the damage resisted, on average: from 0 to 0.75. Under 0: a target weak to it takes that more.
// `penetration`: what the caster leaves out of the resistance (never bringing it under 0).
[[nodiscard]] double average_resisted(Expansion version, std::int32_t caster_level, std::int32_t penetration, MagicTarget const& target) noexcept;
// The same by the resistance alone, its level left out: what counts to be resisted whole.
[[nodiscard]] double average_by_resistance(Expansion version, std::int32_t caster_level, std::int32_t penetration, MagicTarget const& target) noexcept;

// The share this one loses. `roll`: from 0 to 1, 1 left out. Before 3.3.5a never the whole: whole_resisted_chance() says it before.
[[nodiscard]] double resisted_share(Expansion version, double average, double roll) noexcept;

enum class Whole : std::uint8_t
{
    never,
    last_step, // before 3.3.5a: the last quarter of the shares, a player's spells alone
    half,
    full,
};
struct Resistible
{
    Whole whole = Whole::never;
    bool share = false; // each strike and each tick loses its share

    friend bool operator==(Resistible const&, Resistible const&) = default;
};
// What may be resisted of a spell. `effects`: those that reach this target, a bit each.
[[nodiscard]] Resistible resistible(Expansion version, gamedata::Spell const& spell, std::uint8_t effects = 7) noexcept;
// Neither missed nor resisted whole; it may still lose a share (3.x: none of 400 expected).
[[nodiscard]] bool always_hits(gamedata::Spell const& spell) noexcept;
// Percent, to be added to that to be missed. `average`: average_by_resistance().
[[nodiscard]] double whole_resisted_chance(Expansion version, Whole whole, double average, bool caster_of_a_player) noexcept;

// What a unit resists by the kind of the effect, percents: auras 117 (by mechanic) and 178 (by dispel type), each summed.
struct KindResistances
{
    std::array<float, 32> mechanic{};
    std::array<float, 16> dispel{};
};
// That of the spell's dispel type, of its mechanic, and the best of its effects': more to be resisted whole, spells and weapon abilities both.
[[nodiscard]] double kind_resisted(gamedata::Spell const& spell, KindResistances const& resistances, std::uint8_t effects = 7) noexcept;

struct MagicChances // percents
{
    double missed = 0;
    double resisted = 0;
    double deflected = 0;
};
// All of the above in one.
[[nodiscard]] MagicChances magic_chances(Expansion version, gamedata::Spell const& spell, MagicCaster const& caster, MagicTarget const& target,
    std::uint8_t effects = 7) noexcept;

enum class MagicOutcome : std::uint8_t
{
    landed,
    missed,
    resisted,
    deflected,
};
// What the client is told: before 3.3.5a, both are "resisted".
[[nodiscard]] MagicOutcome magic_outcome(Expansion version, MagicChances const& chances, double roll) noexcept;

// Percent. `critical`: of the caster, for the school; `taken`: more or less, of the target.
[[nodiscard]] double magic_critical_chance(bool caster_of_a_player, float critical, float taken) noexcept;

// What becomes of a spell on one of its targets, whatever it strikes with; the numbers are those of the clients.
enum class SpellHit : std::uint8_t
{
    landed = 0,
    missed = 1,
    resisted = 2,
    dodged = 3,
    parried = 4,
    blocked = 5,
    evaded = 6,
    immune = 7,
    deflected = 9,
    reflected = 11,
};
struct SpellTarget
{
    bool dead = false;    // nothing stops it then
    bool evades = false;  // a creature on its way home
    bool helped = false;  // the spell is for its good: only an immunity stops it
    bool immune = false;  // to the whole of it; a spell that no immunity stops (attribute 0x20000000) is looked at here
    float reflected = 0;  // percent; 0 if the spell cannot be sent back
    float kind_resisted = 0; // of an ability, as MagicTarget's of a spell
    float deflected = 0;     // the same
};
struct SpellRolls // from 0 to 1, 1 left out
{
    double reflected = 0;
    double hit = 0;
};
// In order: dead, evading; for its good, immune or not; sent back, before all the rest; immune; not to be avoided (attribute 0x40 of the fourth
// field); then one roll. `magic`: for a spell of magic (magic_chances()). `weapon`: for one that strikes with a weapon (table(), Blow::ability or
// ranged). A spell that is neither lands.
[[nodiscard]] SpellHit spell_hit(Expansion version, gamedata::Spell const& spell, SpellTarget const& target, MagicChances const& magic, Table const& weapon,
    SpellRolls const& rolls) noexcept;

} // namespace cm::combat
