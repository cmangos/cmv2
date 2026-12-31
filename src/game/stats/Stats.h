// SPDX-License-Identifier: MIT
// A character's characteristics, computed from what it is (its base, by StatTables), what changes it (Modifiers)
// and what it holds in its hands: compute(), a pure function. Everything is made again each
// time, there is no state and nothing to keep in step. The result is what the fight and the spells read, and what the
// client is shown.
//
// Checked on official characters: eight of 2.4.1 written in the tests, and some 1 700 from 2.3.0 to 3.3.5a that who has them can
// compute again. What was read on them, where other servers do otherwise:
//   - an attribute is rounded twice: whole(own x %) + whole(bonus x %), the two numbers the client is sent. The percents of what is
//     on the character for a time are all in the bonus, those of its passives on both sides, and what a passive adds is its own;
//   - the armour of the items is rounded to the nearest, then the agility and the bonuses are added;
//   - health and mana are rounded to the nearest, their percent being a number of 32 bits;
//   - 2.4.3: the percent of a shield's block value leaves the strength's part alone. The value is 1 at least, always;
//   - a part of an attribute that gives attack power ("45 % of your intellect") is in the base power, not in the bonus;
//   - the ranged damage: the total power rounded, the ammunition outside of the percents;
//   - an attribute may be under 0, and is sent so; the power it gives stops at 0 (a point for each beyond 10);
//   - a druid has no power from its level; since 3.3 a priest, a mage and a warlock have two points of it for a strength;
//   - an off hand has half the power, without its fraction: 553 gives it 276;
//   - an empty off hand strikes for 1 to 1, and without a ranged weapon the ranged critical strikes are the unarmed;
//   - 3.3.5a: the dodge and the parry shown are diminished already, the rating's points of defense with the rest;
//   - the health regained: ClassLevel; seated, a third more (ten pairs of runs of the same character under the same auras).
// Supposed, nothing seen says it:
//   - 1.12.1: the chances and what comes back, by the formulas everyone uses; the half more when seated;
//   - 3.3.5a: the health regained is that of 2.4.3;
//   - an empty main hand strikes for 1 to 1 as the off one; the druid's fighting forms.
//
// One computation for each version: the steps are the same, and a version's own rules are settled when it is compiled.
#pragma once

#include "gamedata/StatTables.h"
#include "game/stats/Modifiers.h"

#include <array>
#include <cstdint>

namespace cm::stats
{

namespace attack
{
inline constexpr std::size_t main_hand = 0;
inline constexpr std::size_t off_hand = 1;
inline constexpr std::size_t ranged = 2;
inline constexpr std::size_t count = 3;
} // namespace attack

// A druid's form that fights otherwise (the client's SpellShapeshiftForm says which): the others leave it all 0. The
// moonkin of 3.3.5a has no place here yet: it takes its weapon's feral power and keeps its ranged one.
struct FightingForm
{
    std::uint32_t attack_time_ms = 0;  // not 0: strikes with its paws, at this speed, never with its weapon
    bool agility_attack_power = false; // the cat's
    bool feral = false;                // cat and bears: no ranged power, Channel::feral_attack_power counts

    friend bool operator==(FightingForm const&, FightingForm const&) = default;
};

struct Character
{
    std::uint8_t class_id = 0;
    std::uint8_t level = 1;
    BaseStat base;
    // The skills, with their lasting bonuses (races, talents), without the ratings: the defense, and for each attack
    // that of the weapon there, the unarmed one when there is none (the ranged one too).
    std::uint16_t defense_skill = 0;
    std::array<std::uint16_t, attack::count> weapon_skills{};
    // What its spells allow. The client shows a chance to block without a shield, once it can block.
    bool can_dual_wield = false;
    bool can_parry = false;
    bool can_block = false;
    FightingForm form;

    friend bool operator==(Character const&, Character const&) = default;
};

struct Weapon
{
    float min = 0;
    float max = 0;
    std::uint32_t delay_ms = 0; // 0: no weapon there
    bool wand = false;          // no attack power, no ammunition; the percents of its school's spells
    std::uint8_t school = 0;    // of its damage

    friend bool operator==(Weapon const&, Weapon const&) = default;
};

// What strikes. The weapons it may use: a broken or disarmed one is not given.
struct Worn
{
    std::array<Weapon, attack::count> weapons{};
    bool off_hand_taken = false; // by a shield or an object: that hand does not strike
    float ammunition_min = 0;    // damage a second
    float ammunition_max = 0;

    friend bool operator==(Worn const&, Worn const&) = default;
};

// A chance, in percent. The client is shown it with 0.04 for each point of skill beyond (or under) 5 a level, from 0
// to 100; the fight compares the skills itself.
struct Chance
{
    float value = 0;
    float shown = 0;

    friend bool operator==(Chance const&, Chance const&) = default;
};

struct AttackPower
{
    std::int32_t base = 0;
    std::int32_t up = 0;
    std::int32_t down = 0; // 0 or less
    float percent = 0;     // the client's multiplier: 0.1 for 10 % more
    double total = 0;      // never under 0

    friend bool operator==(AttackPower const&, AttackPower const&) = default;
};

struct Attack
{
    float min = 0;
    float max = 0;
    // For a spell that strikes with it: what a second of the weapon's speed is worth in them, by the attack power and the ammunition; and the percents on
    // the whole, that what the spell adds has too.
    float a_second = 0;
    float factor = 1;
    std::uint32_t time_ms = 0; // between two strikes; 0: this attack has no weapon
    Chance crit;
    float hit = 0; // percent, added
    std::int32_t expertise = 0;
    std::int32_t skill = 0; // with the ratings

    friend bool operator==(Attack const&, Attack const&) = default;
};

struct Stats
{
    // Strength, agility, stamina, intellect, spirit: what the client is sent, the total (under 0 when
    // weakened enough) and its two bonuses.
    std::array<std::int32_t, 5> attributes{};
    std::array<std::int32_t, 5> attributes_up{};
    std::array<std::int32_t, 5> attributes_down{}; // 0 or less
    std::uint32_t base_health = 0;
    std::uint32_t base_mana = 0;
    std::uint32_t max_health = 0;
    std::uint32_t max_mana = 0;
    std::uint32_t max_rage = 0; // in tenths
    std::uint32_t max_energy = 0;
    std::uint32_t max_runic_power = 0; // in tenths; since 3.x
    std::array<std::int32_t, 7> resistances{}; // armour, holy, fire, nature, frost, shadow, arcane
    std::array<std::int32_t, 7> resistances_up{};
    std::array<std::int32_t, 7> resistances_down{}; // 0 or less
    AttackPower attack_power;
    AttackPower ranged_attack_power;
    std::array<Attack, attack::count> attacks{};
    std::uint32_t block_value = 0;
    Chance dodge;
    Chance parry;
    Chance block;
    std::int32_t defense = 0; // the skill with its rating
    std::array<Chance, 7> spell_crit{}; // by school; `shown` from 0 to 100, no skill
    float spell_hit = 0;
    std::array<std::int32_t, 7> spell_damage_up{}; // by school
    std::array<std::int32_t, 7> spell_damage_down{};
    std::array<float, 7> spell_damage_factor{}; // 1 without a percent
    std::int32_t healing = 0;
    std::array<std::int32_t, 7> target_resistances{}; // of a target, by school, left out by its strikes: 0 or less
    std::int32_t spell_penetration = 0;               // the part common to fire to arcane, as the client is sent it
    float cast_time_factor = 1; // 1 / 1.1 for 10 % faster
    float armor_penetration = 0; // percent
    std::array<std::uint32_t, rating::count> ratings{};
    // What comes back each second. The tick and the rates of the server are the world's (world/Regen.h).
    float mana_regen = 0;
    float mana_regen_casting = 0; // within five seconds of a spell
    float health_regen = 0;        // out of combat, standing
    float health_regen_seated = 0; // and sitting, asleep or on its knees
    float health_regen_combat = 0;
    float energy_regen = 0;
    float rage_decay = 0; // out of combat, in tenths, a runic power's too
    float rage_regen = 0; // in tenths, in combat and out of it: there, against what goes away
    float runic_regen = 0;
    std::array<float, 4> rune_regen{0.1F, 0.1F, 0.1F, 0.1F}; // blood, unholy, frost, death: a part of one, so ten seconds each

    friend bool operator==(Stats const&, Stats const&) = default;
};

// `rates`: those of the character's class at its level, in the same version of the game.
[[nodiscard]] Stats compute(link::Expansion version, ClassLevel const& rates, Character const& character, Modifiers const& modifiers,
                            Worn const& worn) noexcept;
// The same, the rates taken from the tables.
[[nodiscard]] inline Stats compute(StatTables const& tables, Character const& character, Modifiers const& modifiers, Worn const& worn) noexcept
{
    return compute(tables.version(), tables.at(character.class_id, character.level), character, modifiers, worn);
}

} // namespace cm::stats
