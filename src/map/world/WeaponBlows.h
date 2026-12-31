// SPDX-License-Identifier: MIT
// One strike of a weapon by itself, from the hand of a player on another: what becomes of it (combat/Table.h), what it does (combat/Damage.h), told by
// SMSG_ATTACKERSTATEUPDATE, done by the door of the blows (Blows.h), and the rage of the two. When it comes: Swings.h.
//
// One roll for the table, one for the damage of the weapon, one for each part that may be resisted, in this order.
//
// Not here yet, each where it goes in WeaponBlows.cpp: the shields that absorb (Defenses::shields), what the target's auras make of what it takes
// (Defenses::taken) and of the chances to strike it (Target::missed, critical_taken). What is set off by a strike, the wear of the weapons, the skill that grows:
// Struck, in Happenings.h, has all they need.
#pragma once

#include "map/world/Blows.h"
#include "map/world/MapCopy.h"

namespace cm::map::world
{

// `hand`: the main one or the other. In range, in front: the caller knows. Nothing landed when it may not strike it.
Taken strike_with_weapon(MapCopy& m, entt::entity who, entt::entity on, Hit::Hand hand);

} // namespace cm::map::world
