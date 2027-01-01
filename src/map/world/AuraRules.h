// SPDX-License-Identifier: MIT
// What the kinds of auras are, what goes with a form: rules alone, no world.
#pragma once

#include "gamedata/Spells.h"

#include <cm/link/Expansion.h>

#include <array>
#include <cstdint>
#include <optional>

namespace cm::map::world
{

// Spell::effect_aura, the clients' numbers: those that are more than a characteristic (game/stats/Sources.h knows these).
namespace aura_kind
{
inline constexpr std::uint16_t harms = 3;              // every few seconds, as the three below
inline constexpr std::uint16_t confuses = 5;
inline constexpr std::uint16_t frightens = 7;
inline constexpr std::uint16_t heals = 8;
inline constexpr std::uint16_t stuns = 12;             // this one and those named so below: Controls.h
inline constexpr std::uint16_t heals_a_part = 20;
inline constexpr std::uint16_t gives_a_part_of_mana = 21;
inline constexpr std::uint16_t triggers = 23;           // casts another spell, likewise
inline constexpr std::uint16_t gives_power = 24;
inline constexpr std::uint16_t pacifies = 25;
inline constexpr std::uint16_t roots = 26;
inline constexpr std::uint16_t silences = 27;
inline constexpr std::uint16_t faster = 31;
inline constexpr std::uint16_t slower = 33;
inline constexpr std::uint16_t form = 36;
inline constexpr std::uint16_t drains = 53;            // health, for who cast it
inline constexpr std::uint16_t transforms = 56;         // looks like a creature
inline constexpr std::uint16_t swims_faster = 58;
inline constexpr std::uint16_t pacifies_and_silences = 60;
inline constexpr std::uint16_t disarms = 67;
inline constexpr std::uint16_t absorbs = 69;           // damage of its schools
inline constexpr std::uint16_t immune_to_mechanic = 77; // the other immunities: game/spells/Immunities.h
inline constexpr std::uint16_t walks_on_water = 104;   // these three: MoveModes.h
inline constexpr std::uint16_t falls_slowly = 105;
inline constexpr std::uint16_t hovers = 106;
inline constexpr std::uint16_t falls_safely = 144;     // so many yards less (Death.cpp)
inline constexpr std::uint16_t damage_taken_from_it = 271; // percent, by who put it, for the spells the effect is for; 3.3.5a
inline constexpr std::uint16_t damage_taken = 87;      // percent, of its schools
inline constexpr std::uint16_t harms_a_part = 89;      // of all the health of who has it, every few seconds
inline constexpr std::uint16_t absorbs_for_mana = 97;
inline constexpr std::uint16_t modifies = 107;         // more or less of a value of its spells
inline constexpr std::uint16_t modifies_a_part = 108;  // a part of it
inline constexpr std::uint16_t resists_mechanic = 117;     // percent, more to resist it whole
inline constexpr std::uint16_t healing_taken = 118;    // percent
inline constexpr std::uint16_t always_faster = 129;
inline constexpr std::uint16_t keeps_points = 148;     // of combo: ComboPoints.h
inline constexpr std::uint16_t also_faster = 171;
inline constexpr std::uint16_t resists_dispel_type = 178; // as 117
inline constexpr std::uint16_t shorter_mechanic = 232;       // harmful auras with this mechanic last less, all these together
inline constexpr std::uint16_t shorter_mechanic_alone = 234; // the most of them alone
inline constexpr std::uint16_t resists_dispels = 235;        // of its enemies
inline constexpr std::uint16_t shorter_defense_type = 245;   // 3.3.5a
inline constexpr std::uint16_t shorter_dispel_type = 246;    // 3.3.5a
inline constexpr std::uint16_t disarms_other_hand = 254;    // 3.3.5a: a shield too
inline constexpr std::uint16_t disarms_ranged = 278;        // 3.3.5a
inline constexpr std::uint16_t critical_ticks = 286;   // of the spells it names, those of who has it may be
} // namespace aura_kind

[[nodiscard]] bool harms_by_ticks(std::uint16_t kind) noexcept;

// Spell::effect: the aura is for who has it, and is lent to its party or to its raid (AreaAuras.h).
[[nodiscard]] constexpr bool is_lent(std::uint8_t effect) noexcept
{
    return effect == 35 || effect == 65;
}

inline constexpr std::int32_t last_form = 64;

[[nodiscard]] bool puts_an_aura(std::uint8_t effect) noexcept;
[[nodiscard]] std::uint8_t aura_effects(gamedata::Spell const& spell); // those of its effects that do, a bit each
// Of a passive: it acts on who has it, not only on its pet, its enemies, its owner.
[[nodiscard]] bool acts_on_who_has_it(std::uint8_t effect) noexcept;
// A passive that is laid on a group or a raid too: who has it shows it, in 3.3.5a, and a group's in 1.12.1. Any other is never shown.
[[nodiscard]] bool passive_is_shown(link::Expansion version, gamedata::Spell const& spell) noexcept;
// A cast of a spell with this aura does all it says. Not: a passive's, that is left out.
[[nodiscard]] bool is_handled(link::Expansion version, std::uint16_t aura) noexcept;
// A spell as a whole, by whom it is for and what it does by itself, whoever it is cast on.
[[nodiscard]] bool is_helpful(gamedata::Spell const& spell) noexcept;
// Cast on someone: what is for anyone, as a dispel, helps a friend and harms an enemy.
[[nodiscard]] bool harms(gamedata::Spell const& spell, bool an_enemy) noexcept;
// These effects of it, once they are on someone, are shown as something that harms: those alone, whatever else the spell does to others. `an_enemy`: of
// who cast it. As the official servers.
[[nodiscard]] bool aura_harms(gamedata::Spell const& spell, std::uint8_t effects, bool an_enemy) noexcept;
// One of its effects should cast another spell, and names none, nor holds how much a script would do: it does nothing. The third one of a cat's form.
[[nodiscard]] bool casts_nothing(gamedata::Spell const& spell, std::size_t effect);

// The spells whose passives a form has while it lasts; 0: no more.
[[nodiscard]] std::array<std::uint32_t, 2> passives_of_form(std::uint8_t form) noexcept;
[[nodiscard]] std::uint32_t looks_of_creature(std::uint32_t entry) noexcept; // of those that the players' spells make of someone; 0: another one
[[nodiscard]] std::uint32_t looks_of_form(std::uint8_t form, std::uint8_t race) noexcept; // the model; 0: its own
[[nodiscard]] std::optional<std::uint8_t> power_of_form(std::uint8_t form) noexcept;       // nothing: its class's
[[nodiscard]] std::uint8_t power_of_class(std::uint8_t class_id) noexcept;

} // namespace cm::map::world
