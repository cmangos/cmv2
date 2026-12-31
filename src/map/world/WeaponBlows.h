// SPDX-License-Identifier: MIT
// One strike of a weapon by itself, from the hand of a player on another: what becomes of it (combat/Table.h), what it does (combat/Damage.h), told by
// SMSG_ATTACKERSTATEUPDATE, done by the door of the blows (Blows.h), and the rage of the two. When it comes: Swings.h.
//
// One roll for the table, one for the damage of the weapon, one for each part that may be resisted, in this order. Who is immune to all of it is not even
// aimed at.
//
// And what a spell that strikes with a weapon asks of it: Spell::defense_type 2 (near) or 3 (far). It goes the way of the others (settled() of Effects.h, harm()
// of SpellDamage.h), and differs in this:
//   it misses        by the skill of the weapon; without the 19 % of a second weapon. Dodged and parried when near, whatever its school (measured, 3.x: holy ones
//                    are parried as the others)
//   blocked          before anything, and it does nothing: those with blocked_whole. Any other by a roll of its own, when it arrives: the value of the shield off
//   critical         by a roll of its own, twice as much
//   its damage       that of the weapon and what it adds, in the order of its effects: "150 %" is for the weapon and what was added before it (the texts of the
//                    clients: 150 and 150 % are "plus 225"). Some count the power for a normal speed of the weapon: combat::normal_seconds()
//
// Not here yet: what is set off by a strike, the wear of the weapons, the skill that grows: Struck, in Happenings.h, has all they need.
#pragma once

#include "game/combat/Table.h"
#include "game/spells/Formulas.h"
#include "gamedata/Spells.h"
#include "map/world/Blows.h"
#include "map/world/MapCopy.h"

#include <cstdint>

namespace cm::map::world
{

// `hand`: the main one or the other. In range, in front: the caller knows. Nothing landed when it may not strike it.
Taken strike_with_weapon(MapCopy& m, entt::entity who, entt::entity on, Hit::Hand hand);

// --- For a spell ---

[[nodiscard]] bool strikes_with_a_weapon(gamedata::Spell const& spell) noexcept;
[[nodiscard]] Hit::Hand hand_of(gamedata::Spell const& spell) noexcept;
[[nodiscard]] bool is_weapon_damage(std::uint8_t effect) noexcept;

struct Ability
{
    gamedata::Spell const& spell;
    entt::entity by = entt::null;
    entt::entity on = entt::null;
    spells::Caster const& how;
};
// To be missed, dodged, parried, and blocked if that stops it whole.
[[nodiscard]] combat::Table chances_of(MapCopy const& m, Ability const& it);
[[nodiscard]] double critical_chance_of(MapCopy const& m, Ability const& it);
// Its effects that are damage of the weapon, together.
[[nodiscard]] double weapon_damage(MapCopy& m, entt::entity who, gamedata::Spell const& spell, std::uint8_t effects, spells::Caster const& how);
// When it arrives: a shield takes a part of it.
[[nodiscard]] bool is_blocked(MapCopy& m, entt::entity by, entt::entity on, gamedata::Spell const& spell);
// What one leaves of the other's armour.
[[nodiscard]] double armor_against(MapCopy const& m, entt::entity by, entt::entity on);
// Who was struck, if it has rage. `raw`: before the armour; `damage`: after it, before what is blocked and absorbed.
void angers(MapCopy& m, entt::entity by, entt::entity on, double raw, double damage);

} // namespace cm::map::world
