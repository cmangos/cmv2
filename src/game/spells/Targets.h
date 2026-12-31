// SPDX-License-Identifier: MIT
// Whom a spell is for, as far as the spell itself says: who casts it, the one unit it is cast on, or those a world must be
// asked for (who stands around, who is in the party, a place, an object). Without a world, the first two are settled here.
#pragma once

#include "game/spells/CastResult.h"
#include "gamedata/Spells.h"

#include <array>
#include <cstdint>

namespace cm::spells
{

enum class Where : std::uint8_t
{
    nowhere,  // it says nothing
    caster,
    pet,      // the one who casts has, or whom it charms
    master,
    target,   // the unit it is cast on
    around,   // several units: around a place, in front, in reach
    place,    // where something comes or goes: no unit
    object,   // a game object, a lock
    channel,  // what the channel of its caster already aims at
    unknown,  // a kind nobody needed yet
};
enum class Side : std::uint8_t
{
    any,
    enemy,
    friendly,
    party,
    raid,
};
struct TargetRule
{
    Where where = Where::nowhere;
    Side side = Side::any;

    friend bool operator==(TargetRule const&, TargetRule const&) = default;
};
// What a value of Spell::implicit_target_a or _b means; the numbers are the clients', the same in the three versions.
[[nodiscard]] TargetRule target_rule(std::uint8_t implicit) noexcept;

// The unit a spell must be cast on: of which side. Where::nowhere: it needs none; Where::pet: its caster's.
[[nodiscard]] TargetRule target_needed(gamedata::Spell const& spell) noexcept;

// Its effects, a bit each, by who has them.
struct Reach
{
    std::uint8_t caster = 0;
    std::uint8_t target = 0; // the unit it is cast on
    std::uint8_t pet = 0;
    std::uint8_t allies = 0; // of a group: Allies.h. Who casts, or the unit it is cast on, has them too, and is counted above
    std::uint8_t enemies = 0; // around, or in front: Enemies.h
    std::uint8_t jumps = 0;   // from who is counted above, to others: likewise
    std::uint8_t ground = 0;  // laid there: likewise
    std::uint8_t here = 0;    // another spell that who casts sets off where it stands: for nobody by itself
    std::uint8_t world = 0;  // to be asked of the world: who is around, places, objects
    std::uint8_t unknown = 0; // by a kind of target not known here: not to be cast

    friend bool operator==(Reach const&, Reach const&) = default;
};
// `on_unit`: it is cast on a unit (the client names it), another than who casts. An effect that says nothing goes to that unit,
// or to who casts.
[[nodiscard]] Reach reach_of(gamedata::Spell const& spell, bool on_unit) noexcept;

// The unit it is cast on, as seen by who casts.
struct Aimed
{
    bool itself = false; // who casts
    bool attackable = false;
    bool helpable = false;
    bool in_party = false; // itself too
    bool in_raid = false;  // likewise, and all of the party
    bool alive = true;
};
// Whether it is of the side the spell needs; null: no unit is given.
[[nodiscard]] CastResult side_refusal(gamedata::Spell const& spell, Aimed const* aimed) noexcept;

} // namespace cm::spells
