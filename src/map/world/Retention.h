// SPDX-License-Identifier: MIT
// What a player's movements wait for before the others are told. The client of who sees a player replays its movements at the pace of their
// times, behind a margin it sizes by itself: the greatest lateness of the last ones, taken again when the player sets off. Movements that all
// come at once give it none; then a turn of the mouse finds nothing ahead of it, goes too far and comes back: a jump on the screen.
//
// So the first movement after a stand is held WorldRules::margin, and goes with its true time: it comes late, and the margin is there for the
// whole run. What follows from the same player waits behind it, in its order. The player itself is where it says at once: only what is told
// waits. The official servers held some of them about as long, by sending several together.
#pragma once

#include "map/world/MapCopy.h"

#include <deque>
#include <optional>
#include <utility>
#include <vector>

namespace cm::map::world
{

struct Shared;

// The departures that are held in a realm, the first due first: the margin is the same for all.
using Departures = std::deque<std::pair<Clock::time_point, Guid>>;

// To those who see it: now, or behind what is held. `departs`: the first after a stand.
void tell_in_order(MapCopy& m, entt::entity who, client::Opcode opcode, Bytes body, bool departs);
// All that is held of it goes now: what is to be told next must come after.
void let_go(MapCopy& m, entt::entity who);
// `session` sees it no more: it is told nothing of what is held.
void withhold(MapCopy& m, entt::entity who, std::uint64_t session);

// Of the whole realm: what is due by now; when the next is.
void release_due(Shared& shared);
[[nodiscard]] std::optional<Clock::time_point> next_due(Shared const& shared);

} // namespace cm::map::world
