// SPDX-License-Identifier: MIT
#include "game/movement/LiftPath.h"

#include <algorithm>
#include <utility>

namespace cm::movement
{

LiftPath::LiftPath(std::vector<LiftStep> steps) : m_steps(std::move(steps))
{
    std::ranges::stable_sort(m_steps, {}, &LiftStep::time_ms);
}

Point LiftPath::offset_at(std::uint32_t clock_ms) const noexcept
{
    if (m_steps.empty())
        return {};
    auto const time = period_ms() != 0 ? clock_ms % period_ms() : 0;
    auto const next = std::ranges::upper_bound(m_steps, time, {}, &LiftStep::time_ms);
    if (next == m_steps.begin())
        return next->offset;
    auto const& from = *(next - 1);
    if (next == m_steps.end())
        return from.offset;
    float const done = static_cast<float>(time - from.time_ms) / static_cast<float>(next->time_ms - from.time_ms);
    float const left = 1.0F - done;
    auto const mix = [&](float a, float b) { return left * a + done * b; };
    return {mix(from.offset.x, next->offset.x), mix(from.offset.y, next->offset.y), mix(from.offset.z, next->offset.z)};
}

Point turned(std::array<float, 4> const& rotation, Point const& v) noexcept
{
    auto const [x, y, z, w] = rotation;
    Point const t{2 * (y * v.z - z * v.y), 2 * (z * v.x - x * v.z), 2 * (x * v.y - y * v.x)};
    return {v.x + w * t.x + (y * t.z - z * t.y), v.y + w * t.y + (z * t.x - x * t.z), v.z + w * t.z + (x * t.y - y * t.x)};
}

} // namespace cm::movement
