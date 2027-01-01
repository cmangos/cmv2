// SPDX-License-Identifier: MIT
// Who sees whom: seen within 100 yards, until 125 (rules/Rules.h); looked at again once one of them moved 10 yards (WorldRules). Who looks has a client; what
// is seen is anything. All that a client learns of the others goes in one update per turn.
#pragma once

#include "map/world/MapCopy.h"

namespace cm::map::world
{

struct Sight // of who looks
{
    std::vector<Link> seen;
    std::vector<Link> appeared;      // told at the end of the turn, in this order
    std::vector<std::uint64_t> gone; // likewise
};

struct Seen // of everything
{
    std::vector<Link> by; // each has a Sight
};

// The sessions of those who see it and know it already, with its own or not. Those who are to be told of it first, in the update that ends
// this turn, learn there how it is by then.
[[nodiscard]] std::vector<std::uint64_t> watchers(MapCopy const& m, entt::entity of, bool itself);
// It is made for its own client, with those that are near it already: they are given back, what goes with each is still to be told (Subjects::seen).
[[nodiscard]] std::vector<Link> create_self(MapCopy& m, entt::entity entity);
// It leaves the map, for another one or for good: those who see it are told now, by a word of its own, as the official servers do. Out of range is
// for what is still there: too far, somewhere else on the map, or not to be seen.
void leave_sight(MapCopy& m, entt::entity entity);

// `who` sees this one from now on, or no more: told at the end of the turn. Whoever is aboard a ship comes after it (Transports.h).
void see(MapCopy& m, Link const& who, Link const& what);
void forget(MapCopy& m, Link const& who, Link const& what);
// It is aboard now: those who see it and do not know its ship learn of both, in this order, at the end of the turn; and nothing of it meanwhile.
void show_with_its_ship(MapCopy& m, entt::entity passenger);

} // namespace cm::map::world
