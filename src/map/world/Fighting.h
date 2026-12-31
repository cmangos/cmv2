// SPDX-License-Identifier: MIT
// Who may strike whom, and who is in combat: what a flag of the unit tells its client and all that ask here (its items, its trade, what comes back to it, its
// logout, some of its spells).
//
//   begins   for the two, when a spell that harms leaves (even if it still has to fly, or misses) and at each direct blow (Blows.h). A tick is none
//   ends     some seconds after the last of them (the rule combat.leave_time), at the next beat of the server, two seconds apart: from 5 to 7 s after, as
//            from the official servers. At once for who dies, for who leaves the map, and for the winner of a duel: who lost it waits its time
#pragma once

#include "map/world/MapCopy.h"

#include <functional>

namespace cm::map::world
{

inline constexpr std::uint32_t in_combat_flag = 0x00080000; // UNIT_FIELD_FLAGS
[[nodiscard]] bool in_combat(MapCopy const& m, entt::entity who);

// Who else may, besides the two of a duel: nobody yet. A test gives its own.
struct Foes
{
    std::function<bool(entt::entity who, entt::entity whom)> are;
};
// The one place that says it: in a duel alone, for now. That the other one lives, is seen, is near is another matter.
[[nodiscard]] bool may_strike(MapCopy const& m, entt::entity who, entt::entity whom);

// Something hostile between the two, from now on. Not for the dead.
void fight(MapCopy& m, entt::entity who, entt::entity whom);
void stop_fighting(MapCopy& m, entt::entity who);

} // namespace cm::map::world
