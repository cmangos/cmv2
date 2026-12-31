// SPDX-License-Identifier: MIT
// A player that its fear, or its confusion, leads: its client gives the control up, and the server makes it go, by SMSG_MONSTER_MOVE, until the aura ends.
//
//   it begins    its client loses the control, stops where it was, goes; it attacks nobody any more, its target is 0. All of it before the aura is told
//   it flees     as fast as it runs, 20 to 40 yards at a time: away from who frightens it first, then anywhere (measured, 3.x: 17 to 50, half of them 31,
//                and each time in any direction). It wanders: a few yards at a time, never farther than 4.5 from where it was (measured: 4.8 at the most)
//   the way      a straight line on the ground, by our terrain: it ends before a wall, a slope too steep, deep water, a hole. Without the terrain it
//                stays where it is, and the log says so once
//   it is held   stunned or rooted meanwhile: it stops, and goes on when it is free
//   it ends      it stops there, its client has the control again, and its target
//
// What its client says of its own movements meanwhile is not heard. Its place is known at each turn.
#pragma once

#include "game/client/packets/Paths.h"
#include "map/world/MapCopy.h"

#include <cstdint>

namespace cm::map::world
{

enum class Drive : std::uint8_t
{
    none,
    flees,
    wanders, // before the other, when it does both
};
// From now on. `from`: whom it flees; 0, or one that is not there: nobody.
void drive(MapCopy& m, entt::entity who, Drive how, std::uint64_t from);
[[nodiscard]] bool is_driven(MapCopy const& m, entt::entity who);
// It is about to be rooted: its client would jump to the end of its way.
void stop_on_its_way(MapCopy& m, entt::entity who);
// The server makes it go: all who see it are told, its own client too. The number of that way, for whom and which none are given.
std::uint32_t order_way(MapCopy& m, entt::entity who, client::UnitMove move);

} // namespace cm::map::world
