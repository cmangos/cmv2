// SPDX-License-Identifier: MIT
// What the auras of someone keep away from it, what they let through, and what one takes away when it comes.
//
//   aura               against                          what comes is stopped
//    39                schools                          whole when it harms; what helps goes through, unless the immunity itself is a harm (Banish, Cyclone)
//    40                the damage of schools            the damage alone
//    41                a dispel type                    whole
//    77                a mechanic                       whole if it is the spell's own; an effect's: that effect alone (a slow, not the damage beside it)
//    147               a list of them, by its number    the same. Of these numbers only Bladestorm's is known here: another keeps nothing away
//    37, 38            a kind of effect, of aura        that effect alone
//    267               harmful auras of schools         the auras alone, whatever their dispel type: the damage goes through
//
//   whole              all its effects stopped is the spell stopped; and any of them, for a spell that wants to be whole or not at all
//   what goes through  a spell with attribute 0x20000000: everything. With 0x04000000 of the third field (the taunts), and with 0x00010000 of the second but
//                      for the shields and the banishments: the immunities to a school
//   what goes away     only when the spell of the immunity says so (attribute 0x8000 of the second field): the harmful auras it is against, that very
//                      instant. Never one with 0x20000000, never what helps. A trinket names one mechanic and rids of all that holds or slows
//
// Measured in 3.x: 3,424 harmful auras under Divine Shield, all gone; 532 with 0x20000000, none; without 0x8000, none. 1,681 of these put under it all the
// same; 40 taunts through what stops every school. Under 267: 500 auras without dispel type, of disease, poison and curse refused as those of magic.
// Supposed: the same in 1.12.1 and 2.4.3.
#pragma once

#include "gamedata/Spells.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace cm::spells
{

// An effect of an aura, that keeps something away from who has it.
struct Immunity
{
    gamedata::Spell const* spell = nullptr;
    std::uint8_t effect = 0; // which of the three
    bool harmful = false;    // the aura
};
[[nodiscard]] bool gives_immunity(std::uint16_t aura) noexcept; // Spell::effect_aura

struct Coming
{
    gamedata::Spell const& spell;
    std::uint8_t effects = 7; // those for this target, a bit each
    bool harmful = true;
};
struct Stopped
{
    bool whole = false;
    std::uint8_t effects = 0; // those that do nothing: all of them when it is whole

    friend bool operator==(Stopped const&, Stopped const&) = default;
};
[[nodiscard]] Stopped stopped(std::span<Immunity const> immunities, Coming const& coming) noexcept;

// To the damage alone: a strike of a weapon, a tick of an aura that is there. `by`: the spell of the tick; null: none.
[[nodiscard]] bool immune_to_damage(std::span<Immunity const> immunities, std::uint8_t schools, gamedata::Spell const* by = nullptr) noexcept;

// The aura of `there` goes when `comes` is put. `effects`: those it has, a bit each. That it harms is for who asks to know.
[[nodiscard]] bool rids_of(gamedata::Spell const& comes, gamedata::Spell const& there, std::uint8_t effects = 7) noexcept;

// Refused to who casts it, rather than spent, when all those it is for are immune (a shield on one that had the last too short a time ago).
[[nodiscard]] bool fails_when_immune(gamedata::Spell const& spell) noexcept;

} // namespace cm::spells
