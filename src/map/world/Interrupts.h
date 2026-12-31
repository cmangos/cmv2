// SPDX-License-Identifier: MIT
// A spell that stops another's cast (its effect 68): what it stops, a spell that takes time or a channel, that such an effect may stop and a silence too; and for as
// long as the spell says, the spells of the same schools are closed to who was casting.
//
// In the order of the official servers (3.3.5a): who stopped what, the cast that ends without a reason of its own ("do not report"), then the recovery of every spell it
// knows of these schools, all for the same time.
#pragma once

#include "gamedata/Spells.h"
#include "map/world/MapCopy.h"

namespace cm::map::world
{

// False: it cast nothing that this stops.
bool interrupt(MapCopy& m, entt::entity by, entt::entity on, gamedata::Spell const& with);

} // namespace cm::map::world
