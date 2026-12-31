// SPDX-License-Identifier: MIT
// An aura that who has it lends to its group: of a paladin, a pack of hunters, a true shot. The party in 1.12.1 and 2.4.3, the raid in 3.3.5a: its row says it.
// As the official servers do (measured in 3.x; the versions before are thought to do the same):
//
//   lent       to those in reach when it is cast, then at each beat of who lends it, 4.8 seconds apart, one beat for all it lends: who comes near waits for it.
//              From centre to centre, not a hair more; walls do not count; never to the dead
//   taken back who has it looks by itself, at a beat of its own, 4.7 seconds apart, at all that was lent to it: what comes from too far goes. So one keeps it some
//              time after it went away
//   at once    when one of the two leaves the group (or its party, for one of a party), when one of the two dies or leaves the map, when it ends for who lends it
//   its caster is who lends it. It tells no time. Two that lend the same: AuraWeighing.h says which one acts, or is refused
//
// Neither kept nor taken elsewhere, as what stands on the ground (Ground.h). Not here yet: what a passive lends (Leader of the Pack, a draenei's presence), the pets.
#pragma once

#include "map/world/MapCopy.h"

namespace cm::map::world
{

// Its group is another one, or its party in it: Groups.cpp says so.
void group_changed(MapCopy& m, entt::entity who);

} // namespace cm::map::world
