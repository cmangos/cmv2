// SPDX-License-Identifier: MIT
// What an aura does every few seconds: to harm, to drain, to heal, to give a power. When: Auras.cpp.
//
//   settled when it is put     its amount, with the power, the percents and the talents of who cast it
//   settled at each tick       what is resisted, what its target makes of it, its shields; whether it is critical, in 3.3.5a alone and by an aura of who
//                              cast it
//
// Who cast it may be dead or far: it goes on. Gone from the map too, but for what drains: what it had is left out then, and a tick may kill, since no duel
// is left. A tick keeps nobody in combat, and puts back no cast (Blows.h).
#pragma once

#include "map/world/Auras.h"

#include <cstddef>

namespace cm::map::world
{

// Not for the dead. The aura is a copy: its unit may have it no more afterwards, for a tick may end a duel, or a life.
void tick(MapCopy& m, entt::entity who, Aura const& aura, gamedata::Spell const& spell, std::size_t effect);

} // namespace cm::map::world
