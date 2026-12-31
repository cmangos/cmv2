// SPDX-License-Identifier: MIT
// What is left of the damage, step by step, and the whole of it for a strike and for a spell.
//
//   a strike   the damage of the weapon (stats::Attack, any number between its two) -> armour, for the physical part -> what the table said: critical x 2,
//              crushing x 1.5, glancing less, or blocked: the value of the shield taken off, all of it or all there was -> resilience -> resistance, for the
//              parts that are not physical -> what is absorbed
//   a spell    its amount, with the power of its caster -> resistance, or armour -> critical x 1.5 and what its target takes more or less -> resilience ->
//              blocked, for those of a weapon -> what is absorbed
//
// Measured on official strikes and spells of 3.x: the armour (36,000 strikes of players on 1,200 creatures: 0.4 % from the formula, in the middle); a block of
// the whole value (7,431 out of 7,443); the critical x 2 and the crushing x 1.5 (120,000 and 1,200); the resistance of a spell BEFORE its critical, rounded to
// the nearest; the glancing ones. 2.4.3, on some hundreds: the same critical, crushing and glancing. 1.12.1: the formulas everyone uses.
#pragma once

#include "game/combat/Table.h"
#include "gamedata/Spells.h"

#include <cm/link/Expansion.h>

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace cm::combat
{

inline constexpr std::uint8_t physical = 1; // the masks of the schools, in the three versions: physical, holy, fire, nature, frost, shadow, arcane

// --- One step at a time ---

// What armour stops, from 0 to 0.75, of a striker of this level: armour / (armour + 400 + 85 a level). Since 2.4.3 a level above 59 counts for 5.5.
[[nodiscard]] double armor_share(Expansion version, double armor, std::int32_t striker_level) noexcept;
// The armour that counts. `ignored`: points left out (auras; before 3.3.5a, the equipment's); `percent`: 3.3.5a, of the rating and the talents, out of a
// part of the armour that depends on the target's level only.
[[nodiscard]] double armor_left(double armor, double ignored, double percent, std::int32_t target_level) noexcept;

// What a glancing strike keeps. `points`: the target's defense less the skill of the weapon, with nothing above 5 a level since 2.4.3; `roll`: from 0 to 1.
struct Between
{
    double least = 1;
    double most = 1;
};
[[nodiscard]] Between glancing_kept(Expansion version, std::int32_t points, bool spell_caster) noexcept;
[[nodiscard]] std::int32_t glancing_points(Expansion version, Striker const& striker, Target const& target) noexcept;

// What some abilities count the attack power for: not the speed of the weapon, but that of its sort. `kind`: its subclass, a bit; 0: bare hands.
[[nodiscard]] double normal_seconds(std::uint32_t kind) noexcept;

// x 2 for a weapon, x 1.5 for a spell. `more`: percent, of the gems and the auras, on the whole; `talents`: percent, on what a critical adds.
[[nodiscard]] double critical_factor(bool spell_of_magic, float more, float talents) noexcept;

// Resilience, by the percents its rating is worth (at most what a critical strike loses: a quarter in 2.4.3, a third in 3.3.5a).
struct Resilience
{
    double critical_chance = 0; // percent, off the chance to be struck so: Target::critical_taken, below 0
    double critical_factor = 1; // of a critical one
    double tick_factor = 1;     // of a tick of an aura (since 2.4.3)
    double factor = 1;          // of all, when a player struck (3.3.5a)
};
[[nodiscard]] Resilience resilience(Expansion version, float percent) noexcept;

// A shield of magic: what it takes, in its schools, until nothing is left of it.
struct Shield
{
    std::uint8_t schools = 0;
    std::int32_t left = 0;
    float mana = 0; // for each point taken; 0: it costs nothing

    friend bool operator==(Shield const&, Shield const&) = default;
};
struct Absorbed
{
    std::uint32_t damage = 0;
    std::uint32_t mana = 0;

    friend bool operator==(Absorbed const&, Absorbed const&) = default;
};
// Those that cost nothing first, in their order, then the others while there is mana. What each took is taken off it.
[[nodiscard]] Absorbed absorb(std::span<Shield> shields, std::uint8_t schools, std::uint32_t damage, std::uint32_t mana) noexcept;

// --- The whole ---

struct Defenses
{
    double armor = 0; // that counts: armor_left()
    std::uint32_t block_value = 0;
    double taken = 1; // what its auras make of the damage
    Resilience resilience{};
    std::span<Shield> shields{};
    std::uint32_t mana = 0;
    std::uint32_t health = 0; // for what is more than it had left
};
struct Part // of the damage of a weapon: one, or more for those that also burn
{
    std::uint8_t schools = physical;
    double damage = 0;
    double resisted = 0; // the share: resisted_share()
};
struct DamagePart
{
    std::uint8_t schools = physical;
    std::uint32_t damage = 0; // what is absorbed not taken off, as the client is told
    std::uint32_t absorbed = 0;
    std::int32_t resisted = 0;

    friend bool operator==(DamagePart const&, DamagePart const&) = default;
};
struct Damage
{
    std::vector<DamagePart> parts;
    std::uint32_t total = 0; // what the health loses
    std::uint32_t blocked = 0;
    std::uint32_t mana = 0; // that the shields cost
    std::uint32_t overkill = 0;
    double for_rage = 0; // for who strikes (Rage.h): before what is blocked and absorbed. A dodged or parried one gives the rage of the strike it would have been
    double raw = 0;      // as the health would lose it without armour, block nor shield: for the rage of who is struck

    friend bool operator==(Damage const&, Damage const&) = default;
};
struct StrikeRolls
{
    double glancing = 0.5; // from 0 to 1
};
// `critical`: critical_factor().
[[nodiscard]] Damage strike_damage(Expansion version, Outcome outcome, std::span<const Part> parts, Striker const& striker, Target const& target,
    Defenses const& defenses, double critical, StrikeRolls const& rolls);

struct SpellBlow
{
    std::uint8_t schools = physical;
    double amount = 0;       // with the power of its caster
    double resisted = 0;     // the share: resisted_share()
    double critical = 1;     // critical_factor(), when it is one
    bool tick = false;
    bool blocked = false;    // block_chance()
    bool by_a_player = false;
    std::int32_t caster_level = 1;
};
[[nodiscard]] Damage spell_damage(Expansion version, SpellBlow const& blow, Defenses const& defenses);

// --- What the power of its caster adds to a spell ---

// The share of the power of spells that an effect gets, as the client's row says: 3.3.5a alone. Nothing: the client does not say (1.12.1, 2.4.3), or the
// spell is not of magic and its row says 1, which means nothing there, or it is physical. The whole of it, attack power too: PowerShares.h.
[[nodiscard]] std::optional<double> power_share(Expansion version, gamedata::Spell const& spell, std::size_t effect) noexcept;
// The one everyone reckons where the client says nothing, on what it casts for: 3.5 seconds give the whole, at least 1.5 and at most 7 count; a spell on an
// area gets the half. For an aura that ticks, the share of all its ticks together: 15 seconds give the whole.
[[nodiscard]] double usual_power_share(std::uint32_t cast_ms, bool area) noexcept;
[[nodiscard]] double usual_tick_share(std::uint32_t duration_ms, std::uint32_t period_ms) noexcept;
// What a rank too low for its caster keeps of it. `in_its_row`: the share is the client's, that already counts a spell learned before level 20.
[[nodiscard]] double low_rank_kept(Expansion version, gamedata::Spell const& spell, std::int32_t caster_level, bool in_its_row) noexcept;

} // namespace cm::combat
