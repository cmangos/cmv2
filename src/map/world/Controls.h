// SPDX-License-Identifier: MIT
// What takes a player's control away: stunned, rooted, silenced, pacified, disarmed, afraid, confused. Made again from its auras by settle(); and all that keeps a player where
// it stands, whatever it is: its death, its logout, a film, an aura. It has one root for all of them:
//
//   it comes      a cast that it forbids is stopped (SMSG_SPELL_FAILURE), its client is ordered to stand rooted, then it is told of the aura, then of its flags
//   it goes       likewise: free, then the aura, then the flags
//   two together  the client is ordered once, when the first comes, and freed when the last goes: measured on the official servers of 3.x
//   the flags     UNIT_FIELD_FLAGS: stunned (also dead, or leaving), silenced, pacified, disarmed. Whoever must know looks at them: the swings, the items, a
//                 trade. The checks of a cast look at the auras (Situation.h). What is only rooted has none
//   it may turn   rooted, not stunned: nobody goes anywhere, but who is rooted looks where it wants
//   disarmed      the weapon is not taken off: its hand strikes bare, and what asks for a weapon does nothing (Stats.cpp)
//   frozen        a state of the unit (UNIT_FIELD_AURASTATE), while a frost stuns or roots it
//   damage        ends some of them, not at the first blow: their client's rows say that they listen to it. What they bear is drawn when they come,
//                 by the level of who they hold (measured in 3.x, supposed of the others); every blow and every tick counts, not what a shield took
//
//   afraid,       it casts nothing, and the server makes it flee or wander: Drives.h
//   confused
//
// Not here yet: to be charmed.
#pragma once

#include "gamedata/Spells.h"
#include "map/world/MapCopy.h"

#include <cstdint>
#include <vector>

namespace cm::map::world
{

enum class Hold : std::uint8_t // a bit each
{
    death = 0x01,
    logout = 0x02,
    film = 0x04,
    stun = 0x08,
    root = 0x10,
};
// It is held for this from now on, or no more. Its client is ordered when that changes something.
void hold(MapCopy& m, entt::entity who, Hold why, bool on);
// No more, and its client knows it by itself.
void forget_hold(MapCopy& m, entt::entity who, Hold why);
// It may go nowhere, for whatever reason.
[[nodiscard]] bool is_held(MapCopy const& m, entt::entity who);
// Rooted, and no more than that.
[[nodiscard]] bool may_turn(MapCopy const& m, entt::entity who);

// From its auras: settle() calls it. The second one once its speed is made again: what leads it goes at that speed.
void refresh_controls(MapCopy& m, entt::entity who);
void refresh_drive(MapCopy& m, entt::entity who);

// The hands whose weapon was taken away: 1 the main one, 2 the other, 4 the ranged one.
[[nodiscard]] std::uint8_t disarmed_hands(MapCopy const& m, entt::entity who);

// How much damage an aura of this spell bears on this one. 0: no matter how much.
[[nodiscard]] std::uint32_t damage_it_bears(MapCopy& m, entt::entity on, gamedata::Spell const& spell);
// The auras that this damage ends, by Aura::id: what they bore was all used. Not one of `by`, the spell that strikes.
[[nodiscard]] std::vector<std::uint32_t> worn_through(MapCopy& m, entt::entity who, std::uint32_t damage, std::uint32_t by);

} // namespace cm::map::world
