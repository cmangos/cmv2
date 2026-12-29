// SPDX-License-Identifier: MIT
// What a map has to do at a time to come: a logout that ends, a clock to ask. A heap by time, read at the head of the turn: only what is
// due is looked at, never what waits. Those due in one turn go by time, then by GUID, then in the order they were added.
//
// A deadline names its entity by its GUID and generation: one that is gone is passed over. Nothing is taken out: later() gives a number, that
// whoever set it keeps, and compares when it comes. So whoever sets one again and again leaves the old ones behind, while they last.
//
// Nothing here outlives the map.
#pragma once

#include "map/world/Entities.h"

#include <cstddef>
#include <vector>

namespace cm::map::world
{

class MapCopy;
struct Deadline;
using Due = void (*)(MapCopy& map, entt::entity entity, Deadline const& deadline);

struct Deadline
{
    Clock::time_point at; // what follows it counts from there: the turn may come up to a turn later
    EntityRef of;
    Due due = nullptr;
    std::uint64_t number = 0;
};

class Deadlines
{
public:
    // Its number, never 0.
    std::uint64_t add(Clock::time_point at, EntityRef of, Due due);
    // Those due by `now`, in their order, taken out and put at the end of `out`.
    void take(Clock::time_point now, std::vector<Deadline>& out);
    [[nodiscard]] std::size_t size() const noexcept { return m_heap.size(); }

private:
    static bool later(Deadline const& a, Deadline const& b) noexcept;

    std::vector<Deadline> m_heap;
    std::uint64_t m_added = 0;
};

} // namespace cm::map::world
