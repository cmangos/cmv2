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
// It leaves: those who see it are told at the end of the turn.
void forget_all(MapCopy& m, entt::entity entity);

} // namespace cm::map::world
