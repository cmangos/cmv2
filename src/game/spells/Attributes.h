// SPDX-License-Identifier: MIT
// The bits of a spell that its rules read, by the field that has them. The same in the three versions, unless it says so: a
// field a version has not is 0 there.
#pragma once

#include "gamedata/Spells.h"

#include <cm/link/Expansion.h>

#include <algorithm>
#include <cstdint>

namespace cm::spells
{

// Spell::attributes
namespace attribute
{
inline constexpr std::uint32_t ranged_slot = 0x00000002; // it goes through the ranged weapon
inline constexpr std::uint32_t next_swing_quiet = 0x00000004;
inline constexpr std::uint32_t ability = 0x00000010; // no spell: neither haste nor silence
inline constexpr std::uint32_t trade_skill = 0x00000020;
inline constexpr std::uint32_t passive = 0x00000040;
inline constexpr std::uint32_t hidden = 0x00000080; // of the spell book, of the auras shown
inline constexpr std::uint32_t held_item = 0x00000200; // on the weapon in hand
inline constexpr std::uint32_t next_swing = 0x00000400;
inline constexpr std::uint32_t by_day = 0x00001000;
inline constexpr std::uint32_t by_night = 0x00002000;
inline constexpr std::uint32_t indoors = 0x00004000;
inline constexpr std::uint32_t outdoors = 0x00008000;
inline constexpr std::uint32_t not_shapeshifted = 0x00010000;
inline constexpr std::uint32_t stealthed = 0x00020000;
inline constexpr std::uint32_t npc_level_scaling = 0x00080000;
inline constexpr std::uint32_t ends_attack = 0x00100000; // that of who casts it
inline constexpr std::uint32_t no_active_defense = 0x00200000; // neither dodged, nor parried, nor blocked
inline constexpr std::uint32_t while_dead = 0x00800000;
inline constexpr std::uint32_t while_mounted = 0x01000000;
inline constexpr std::uint32_t recovery_on_event = 0x02000000; // it recovers from when its aura ends
inline constexpr std::uint32_t is_debuff = 0x04000000;
inline constexpr std::uint32_t while_sitting = 0x08000000;
inline constexpr std::uint32_t out_of_combat = 0x10000000;
inline constexpr std::uint32_t no_immunities = 0x20000000; // nothing makes one immune to it, nor rids one of it
inline constexpr std::uint32_t not_cancelable = 0x80000000;
} // namespace attribute

// Spell::attributes_ex
namespace attribute_ex
{
inline constexpr std::uint32_t all_power = 0x00000002; // it takes all there is
inline constexpr std::uint32_t channelled = 0x00000004;
inline constexpr std::uint32_t self_channelled = 0x00000040;
inline constexpr std::uint32_t peaceful_target = 0x00000100; // one that does not fight
inline constexpr std::uint32_t while_stealthed = 0x00000020; // casting it does not end stealth
inline constexpr std::uint32_t starts_attack = 0x00000200;
inline constexpr std::uint32_t no_threat = 0x00000400; // to send it on someone is no fight
inline constexpr std::uint32_t immunity_purges = 0x00008000; // the immunity it gives also takes away what is there already
inline constexpr std::uint32_t not_on_caster = 0x00080000;
inline constexpr std::uint32_t finishing_damage = 0x00100000;
inline constexpr std::uint32_t finishing_duration = 0x00400000;
inline constexpr std::uint32_t less_when_missed = 0x08000000; // most of its cost is given back
inline constexpr std::uint32_t finishing = finishing_damage | finishing_duration; // it takes the combo points
} // namespace attribute_ex

// Spell::attributes_ex_b
namespace attribute_ex_b
{
inline constexpr std::uint32_t dead_target = 0x00000001;
inline constexpr std::uint32_t through_walls = 0x00000004;
inline constexpr std::uint32_t any_level_target = 0x00000008;
inline constexpr std::uint32_t auto_repeat = 0x00000020;
inline constexpr std::uint32_t quiet_failure = 0x00000080;
inline constexpr std::uint32_t jumps_from_caster = 0x00001000; // to the nearest of who casts, not of the one before
inline constexpr std::uint32_t while_invisible = 0x00004000; // nor does it end invisibility
inline constexpr std::uint32_t keeps_attack_timers = 0x00020000;
inline constexpr std::uint32_t without_its_form = 0x00080000; // its forms bind only who is in one
inline constexpr std::uint32_t attack_after_cast = 0x00100000;
inline constexpr std::uint32_t no_initial_threat = 0x00400000; // likewise
inline constexpr std::uint32_t mana_still_comes = 0x02000000; // its cost does not slow what comes back
inline constexpr std::uint32_t no_school_immunities = 0x04000000;
inline constexpr std::uint32_t no_action = 0x10000000; // it ends nothing that an action ends
} // namespace attribute_ex_b

// Spell::attributes_ex_c
namespace attribute_ex_c
{
inline constexpr std::uint32_t blocked_whole = 0x00000008;    // one that is blocked does nothing; the others lose the value of the shield
inline constexpr std::uint32_t before_the_delay = 0x00000010; // who is raised need not wait for its corpse
inline constexpr std::uint32_t on_player = 0x00000100;
inline constexpr std::uint32_t main_hand_weapon = 0x00000400;
inline constexpr std::uint32_t battleground = 0x00000800; // only there
inline constexpr std::uint32_t on_ghost = 0x00001000;
inline constexpr std::uint32_t lasts_in_death = 0x00100000; // its aura
inline constexpr std::uint32_t stops_auto_repeat = 0x00400000; // a wand's shots: another cast and they stop
inline constexpr std::uint32_t off_hand_weapon = 0x01000000;
inline constexpr std::uint32_t as_a_tick = 0x02000000;      // its damage disturbs no cast
inline constexpr std::uint32_t any_condition = 0x10000000;  // neither its caster's state nor its target's counts
inline constexpr std::uint32_t no_modifiers = 0x20000000;   // neither talents nor haste
} // namespace attribute_ex_c

// Spell::attributes_ex_d
namespace attribute_ex_d
{
inline constexpr std::uint32_t while_casting = 0x00000080; // beside another spell, neither stopping the other
inline constexpr std::uint32_t weapon_speed_cost = 0x00000400;
inline constexpr std::uint32_t not_in_arena = 0x00010000;
inline constexpr std::uint32_t jumping_missile = 0x00040000; // a shield, a hammer: it goes from one to another
inline constexpr std::uint32_t never_bounces = 0x00100000; // a stronger aura of its kind does not keep it out
inline constexpr std::uint32_t flying_area = 0x04000000;   // only where one may fly
// Of its first effect, the two next bits of the others: when this effect finds nothing to dispel the spell is refused, whatever else it does.
inline constexpr std::uint32_t fails_with_nothing_to_dispel = 0x20000000;
} // namespace attribute_ex_d

// Spell::attributes_ex_e: since 2.4.3
namespace attribute_ex_e
{
inline constexpr std::uint32_t acts_during_channel = 0x00000001; // a channel that goes on whatever one does
inline constexpr std::uint32_t while_stunned = 0x00000008;
inline constexpr std::uint32_t not_on_player = 0x00000080;
inline constexpr std::uint32_t ticks_at_once = 0x00000200; // when it is put too
inline constexpr std::uint32_t hasted_duration = 0x00002000;
inline constexpr std::uint32_t while_fleeing = 0x00020000;
inline constexpr std::uint32_t while_confused = 0x00040000;
inline constexpr std::uint32_t any_target_state = 0x00200000;
inline constexpr std::uint32_t any_caster_state = 0x01000000;
inline constexpr std::uint32_t always_in_sight = 0x02000000; // no wall between, even when another spell casts it
} // namespace attribute_ex_e

// Spell::attributes_ex_f: 3.3.5a
namespace attribute_ex_f
{
inline constexpr std::uint32_t no_attack = 0x00000004;
inline constexpr std::uint32_t takes_nothing = 0x00000020; // it asks for its cost and what is used up, and takes neither
inline constexpr std::uint32_t not_in_raid = 0x00000800;
inline constexpr std::uint32_t never_put_back = 0x00008000; // by a blow, while it is cast
inline constexpr std::uint32_t category_not_modified = 0x80000000;
} // namespace attribute_ex_f

// Spell::attributes_ex_g: 3.3.5a
namespace attribute_ex_g
{
inline constexpr std::uint32_t disturbs_no_cast = 0x00000040;
} // namespace attribute_ex_g

// Spell::interrupt_flags
namespace interrupt
{
inline constexpr std::uint8_t moving = 0x01;
inline constexpr std::uint8_t pushed_back = 0x02;
inline constexpr std::uint8_t by_a_spell = 0x08; // whose effect is that (68)
inline constexpr std::uint8_t damage = 0x10; // stopped, not put back
} // namespace interrupt

// Spell::aura_interrupt_flags and channel_interrupt_flags
namespace aura_interrupt
{
inline constexpr std::uint32_t damage = 0x00000002; // a tick too
inline constexpr std::uint32_t action = 0x00000004; // a spell cast by who has it
inline constexpr std::uint32_t moving = 0x00000008;
inline constexpr std::uint32_t turning = 0x00000010;
inline constexpr std::uint32_t swimming = 0x00000080;     // it is of the dry land: a horse
inline constexpr std::uint32_t not_swimming = 0x00000100; // it is of the water: a seal
inline constexpr std::uint32_t use_of_item = 0x00002000;
inline constexpr std::uint32_t late_action = 0x00010000; // as `action`, when the cast is over
inline constexpr std::uint32_t standing = 0x00040000; // food and drink: it ends with the seat
inline constexpr std::uint32_t direct_damage = 0x01000000; // not that of a tick
} // namespace aura_interrupt

// Spell::power_type
namespace power
{
inline constexpr std::int8_t health = -2;
inline constexpr std::int8_t mana = 0;
inline constexpr std::int8_t rage = 1;
inline constexpr std::int8_t focus = 2;
inline constexpr std::int8_t energy = 3;
inline constexpr std::int8_t happiness = 4;
inline constexpr std::int8_t rune = 5;
inline constexpr std::int8_t runic = 6;
} // namespace power

// Spell::prevention_type
namespace prevention
{
inline constexpr std::uint8_t silence = 1;
inline constexpr std::uint8_t pacify = 2;
} // namespace prevention

[[nodiscard]] constexpr bool is_channelled(gamedata::Spell const& spell) noexcept
{
    return (spell.attributes_ex & (attribute_ex::channelled | attribute_ex::self_channelled)) != 0;
}
[[nodiscard]] constexpr bool is_passive(gamedata::Spell const& spell) noexcept
{
    return (spell.attributes & attribute::passive) != 0;
}
[[nodiscard]] constexpr bool is_auto_repeat(gamedata::Spell const& spell) noexcept
{
    return (spell.attributes_ex_b & attribute_ex_b::auto_repeat) != 0;
}
[[nodiscard]] constexpr bool is_next_swing(gamedata::Spell const& spell) noexcept
{
    return (spell.attributes & (attribute::next_swing | attribute::next_swing_quiet)) != 0;
}
[[nodiscard]] constexpr bool has_effect(gamedata::Spell const& spell, std::uint8_t effect) noexcept
{
    return std::ranges::find(spell.effect, effect) != spell.effect.end();
}
// One of its effects puts this aura.
[[nodiscard]] constexpr bool has_aura(gamedata::Spell const& spell, std::uint16_t aura) noexcept
{
    return std::ranges::find(spell.effect_aura, aura) != spell.effect_aura.end();
}
// It asks to stand behind its target, by what the descriptions of each version say: two bits together, and a few that have them without asking.
[[nodiscard]] constexpr bool is_from_behind(gamedata::Spell const& spell, link::Expansion version) noexcept
{
    constexpr std::uint8_t rogue = 8; // of Spell::spell_class_set
    constexpr std::uint8_t druid = 7;
    constexpr std::uint32_t pounce = 0x00020000;   // of the first word of its class mask
    constexpr std::uint32_t mutilate = 0x00200000; // of the second
    constexpr std::uint32_t a_throw = 2764;        // by its number: its class mask is that of other spells too
    if ((spell.attributes_ex & attribute_ex::starts_attack) == 0 || (spell.attributes_ex_b & attribute_ex_b::attack_after_cast) == 0)
        return false;
    if (version >= link::Expansion::tbc && spell.spell_class_set == druid && (spell.spell_class_mask[0] & pounce) != 0)
        return false;
    if (version >= link::Expansion::wotlk && spell.spell_class_set == rogue && (spell.spell_class_mask[1] & mutilate) != 0)
        return false;
    return spell.id != a_throw;
}
// The schools it is of, a bit each: 1.12.1 has one, by its number.
[[nodiscard]] constexpr std::uint8_t schools_of(gamedata::Spell const& spell) noexcept
{
    if (spell.school_mask != 0 || spell.school > 6)
        return spell.school_mask;
    return static_cast<std::uint8_t>(1U << spell.school);
}

} // namespace cm::spells
