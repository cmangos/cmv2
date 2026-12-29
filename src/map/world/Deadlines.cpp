// SPDX-License-Identifier: MIT
#include "map/world/Deadlines.h"

#include <algorithm>
#include <tuple>

namespace cm::map::world
{

bool Deadlines::later(Deadline const& a, Deadline const& b) noexcept
{
    return std::tie(a.at, a.of.guid, a.number) > std::tie(b.at, b.of.guid, b.number);
}

std::uint64_t Deadlines::add(Clock::time_point at, EntityRef of, Due due)
{
    m_heap.push_back({.at = at, .of = of, .due = due, .number = ++m_added});
    std::ranges::push_heap(m_heap, &later);
    return m_added;
}

void Deadlines::take(Clock::time_point now, std::vector<Deadline>& out)
{
    while (!m_heap.empty() && m_heap.front().at <= now)
    {
        std::ranges::pop_heap(m_heap, &later);
        out.push_back(m_heap.back());
        m_heap.pop_back();
    }
}

} // namespace cm::map::world
