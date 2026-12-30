// SPDX-License-Identifier: MIT
// The trade between two players: one asks, the client of the other opens by itself, each shows up to six items and money, both accept.
//
//   every request is answered   a client whose request gets no answer never trades again until it comes back; one that asks who was asking it
//                               opens their trade
//   an offer changes            both accords are off, and it is told: at once when its player changed it, at the end of the turn when the item
//                               itself did. Nothing is told that changes nothing: each telling makes the clients take their accord back
//   an item is shown            it stays as it is: not moved, used, destroyed, nor put on (Held::shown); the last place shows one that stays
//                               its owner's
//   both accept                 all is looked at again. What changes hands does so in one time, items and money, or not at all: here, and at
//                               the store, that writes the two characters in one transaction (World::Handlers::together)
//   it is complete              said once it is on the disk. The fields may tell it a moment before, at the end of the turn: a fall in
//                               between undoes it for the two together
//   it ends                     one goes away, dies, leaves, goes to another map, closes its window
//
// Not here: the enchantment of the item in the last place, by the other one.
#pragma once

#include "map/world/MapCopy.h"

namespace cm::map::world
{

// This item of its (its number at the store) is in the window of a trade.
[[nodiscard]] bool is_shown(MapCopy const& m, entt::entity who, std::uint64_t item);
// What these two exchanged is on the disk.
void trade_kept(Shared& shared, Guid a, Guid b);

} // namespace cm::map::world
