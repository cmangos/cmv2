// SPDX-License-Identifier: MIT
// The enemies that a spell is for, when it is for several: those around a place, those in front of who casts, those it jumps to from one to another; and the
// friends that a healing jumps to. Its row says which. As the official servers do (measured in 3.x; nothing says otherwise of the versions before):
//
//   around     from the centre to them in three dimensions, and as far as their own size goes when they are creatures: nothing is added for a player. Around who
//              casts while it runs, two yards more; on the ground, none
//   in front   as far, within an angle
//   how many   as many as the row says, the nearest; else all of them. In 3.3.5a, the damage done at once to more than ten is shared: each has ten parts of as many
//              as there are. Those it misses are not counted, and what stays on the ground is never shared
//   jumps      to the nearest of the one before, ten yards at most from centre to centre; those of a weapon, to the nearest of who casts, in front of it. Never twice
//              to the same. What is left at each jump is in the row
//   a healing  jumps to who lacks the most health, in points and not in parts, and stops rather than to go to one that lacks none. In 3.3.5a, a quarter farther
//
// The world adds what it alone knows: who may strike whom, the walls.
#pragma once

#include "gamedata/Spells.h"

#include <cm/link/Expansion.h>

#include <cstddef>
#include <cstdint>

namespace cm::spells
{

enum class Around : std::uint8_t
{
    nobody,
    caster,
    target,  // the unit it is cast on
    place,   // where its player aimed
    channel, // the place that the channel of its caster keeps
    front,   // of who casts: a cone
};
// Of one of its effects, for the enemies there. Nobody, too, for what is kept on the ground.
[[nodiscard]] Around enemies_of(gamedata::Spell const& spell, std::size_t effect) noexcept;

// An effect that lays its aura on the ground: on whom is there, as long as it is (caster, place). Nobody: it does not.
[[nodiscard]] Around ground_of(gamedata::Spell const& spell, std::size_t effect) noexcept;
// Whether the enemies that are there when it is laid are told in SMSG_SPELL_GO: they are for some rows, not for others.
[[nodiscard]] bool ground_names_them(gamedata::Spell const& spell, std::size_t effect) noexcept;

// Something it does goes where its player aimed: there must be such a place.
[[nodiscard]] bool aims_at_a_place(gamedata::Spell const& spell) noexcept;

// An effect that jumps, from the unit it is cast on.
struct Jumping
{
    std::uint16_t most = 0; // units, the first one counted; 0: it does not jump
    float left = 1;         // of its amount, at each jump
    bool heals = false;
    bool from_caster = false; // to the nearest of who casts, not of the one before
    bool in_front = false;    // of who casts

    explicit operator bool() const noexcept { return most > 1; }
};
[[nodiscard]] Jumping jumping_of(gamedata::Spell const& spell, std::size_t effect) noexcept;

// How far a jump may go, where the rule of the server says `yards`.
[[nodiscard]] float jump_distance(link::Expansion version, bool heals, float yards) noexcept;
// What each has of a damage done at once to `count`, when it is shared above `whole` of them (0: never).
[[nodiscard]] double part_for_each(link::Expansion version, std::size_t count, double whole) noexcept;
// Whether what is there (dx, dy from who looks that way) is within an angle, in degrees, half on each side.
[[nodiscard]] bool within_angle(float orientation, float dx, float dy, double degrees) noexcept;

} // namespace cm::spells
