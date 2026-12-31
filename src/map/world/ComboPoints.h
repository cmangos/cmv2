// SPDX-License-Identifier: MIT
// The points of combo of a rogue, of a cat, and the one of a warrior whose strike was dodged: on one unit at a time, five at most.
//
//   won        by the effect 80 of a spell that did not miss, as it leaves: its client is told before SMSG_SPELL_START, as by the official servers. On another
//              than before, they begin again
//   spent      all of them, by a finishing move that did not miss: told after SMSG_SPELL_GO
//   lost       when the one they are on dies or goes, when who has them does, at the end of their duel. Not by looking at another one, nor out of combat
//   a warrior  a strike of its own that is dodged gives one, for five seconds: that is how the clients know that it may overpower
//   told       to who has them alone. 1.12.1: two of its fields. Since 2.4.3: SMSG_UPDATE_COMBO_POINTS; nobody and none when there are none left
//
// An aura of the kind 148 keeps the points its spell gave for its time only: they go with it when it is over, and stay if others came or they were spent meanwhile.
#pragma once

#include "gamedata/Spells.h"
#include "map/world/MapCopy.h"

#include <cstdint>

namespace cm::map::world
{

// `on`: entt::null, on whomever they are.
[[nodiscard]] std::uint8_t combo_points(MapCopy const& m, entt::entity who, entt::entity on = entt::null);
// `by`: the spell that gives them.
void win_combo_points(MapCopy& m, entt::entity who, entt::entity on, std::int32_t count, gamedata::Spell const& by);
void lose_combo_points(MapCopy& m, entt::entity who);
// The spell takes them.
[[nodiscard]] bool is_finishing(gamedata::Spell const& spell) noexcept;

} // namespace cm::map::world
