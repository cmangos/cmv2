// SPDX-License-Identifier: MIT
#include "game/movement/ShipPath.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace cm::movement
{

namespace
{

constexpr float single(double value) noexcept // what the clients keep of each step
{
    return static_cast<float>(value);
}

std::uint32_t milliseconds(float seconds) noexcept
{
    return static_cast<std::uint32_t>(double{single(double{seconds} * 1000)} + 0.5);
}

float seconds(std::uint32_t milliseconds) noexcept
{
    constexpr double thousandth = 0.0010000000474974513; // theirs
    return single(milliseconds * thousandth);
}

} // namespace

ShipPath::ShipPath(std::span<ShipNode const> nodes, float speed, float acceleration) : m_speed(speed), m_acceleration(acceleration)
{
    if (!(speed > 0) || !(acceleration > 0) || !std::isfinite(speed) || !std::isfinite(acceleration))
        return;
    while (!nodes.empty())
    {
        std::size_t count = 1;
        while (count < nodes.size() && nodes[count].map == nodes.front().map && !nodes[count - 1].leaps)
            ++count;
        auto const here = nodes.first(count);
        nodes = nodes.subspan(count);

        Way way;
        std::vector<Point> points;
        points.reserve(count);
        for (auto const& node : here)
            points.push_back(node.at);
        way.curve = Curve::through(std::move(points));
        way.leg.map = here.front().map;
        way.leg.start_ms = period_ms();
        auto now = way.leg.start_ms;
        float last = 0;
        for (std::size_t i = 1; i + 1 < count; ++i)
        {
            if (!here[i].stops)
                continue;
            float const at = way.curve.length_before(i);
            float const yards = at - last;
            now += way.runs.empty() ? time_from_one_stop(yards) : time_between_stops(yards);
            way.runs.push_back({.arrives_ms = now, .wait_ms = here[i].wait_ms, .ends = at});
            now += here[i].wait_ms;
            last = at;
        }
        float const left = way.curve.length() - last;
        now += way.runs.empty() ? milliseconds(single(double{left} / m_speed)) : time_from_one_stop(left);
        way.runs.push_back({.arrives_ms = now, .wait_ms = 0, .ends = way.curve.length()});
        way.leg.end_ms = now;
        m_ways.push_back(std::move(way));
    }
}

std::uint32_t ShipPath::time_from_one_stop(float yards) const noexcept
{
    float const to_speed = m_speed / m_acceleration;
    float const until = single(double{m_speed} * 0.5) * to_speed; // the yards it takes
    if (yards <= until)
        return milliseconds(single(std::sqrt(double{single((double{yards} + yards) / m_acceleration)})));
    return milliseconds(single(double{to_speed} + single((double{yards} - until) / m_speed)));
}

std::uint32_t ShipPath::time_between_stops(float yards) const noexcept
{
    float const to_speed = m_speed / m_acceleration;
    float const until = single(double{m_speed} * 0.5) * to_speed;
    if (single(0.5 * yards) <= until)
    {
        float const half = single(std::sqrt(double{single(double{yards} / m_acceleration)}));
        return milliseconds(half + half);
    }
    return milliseconds(single(2 * double{to_speed} + single((yards - 2 * double{until}) / m_speed)));
}

float ShipPath::gone(float passed, float all, bool from_stop, bool to_stop) const noexcept
{
    double const speed = m_speed;
    double const more = m_acceleration;
    float const to_speed = m_speed / m_acceleration;
    if (!from_stop && !to_stop)
        return single(speed * passed);
    if (!from_stop)
    {
        float const braking = std::min(to_speed, all);
        float const cruise = all - braking;
        if (passed <= cruise)
            return single(passed * speed);
        double const top = single(braking * more);
        double const since = passed - cruise;
        return single(double{single(since * single((top + top - since * more) * 0.5))} + single(cruise * speed));
    }
    float const gaining = std::min(to_speed, to_stop ? single(all * 0.5) : all);
    if (passed <= gaining)
        return single(double{passed} * single(single(passed * more) * 0.5));
    float const cruise = all - gaining;
    if (!to_stop || passed <= cruise)
        return single(double{single((double{passed} - to_speed) * speed)} + single(double{to_speed} * single(speed * 0.5)));
    double const top = single(gaining * more);
    double const since = passed - cruise;
    double const before = double{single((all - 2 * double{gaining}) * speed)} + single(double{gaining} * single(top * 0.5));
    return single(before + single(since * single(0.5 * (2 * top - since * more))));
}

std::size_t ShipPath::leg_at(std::uint32_t clock_ms) const noexcept
{
    auto const period = period_ms();
    if (period == 0)
        return 0;
    return static_cast<std::size_t>(std::ranges::upper_bound(m_ways, clock_ms % period, {}, [](Way const& one) { return one.leg.end_ms; }) - m_ways.begin());
}

std::vector<ShipPath::Stop> ShipPath::stops() const
{
    std::vector<Stop> out;
    for (auto const& way : m_ways)
        for (auto const& run : way.runs)
            if (run.wait_ms != 0)
                out.push_back({.arrives_ms = run.arrives_ms, .leaves_ms = run.arrives_ms + run.wait_ms});
    return out;
}

ShipPath::Ship ShipPath::at(std::uint32_t clock_ms) const noexcept
{
    auto const period = period_ms();
    if (period == 0)
        return {};
    auto const time = clock_ms % period;
    auto const way = m_ways.begin() + static_cast<std::ptrdiff_t>(leg_at(clock_ms));
    Ship out{.leg = static_cast<std::size_t>(way - m_ways.begin()), .map = way->leg.map};
    auto left = way->leg.start_ms;
    float begun = 0;
    float along = way->curve.length();
    for (std::size_t i = 0; i < way->runs.size(); ++i)
    {
        auto const& run = way->runs[i];
        if (time < run.arrives_ms)
        {
            along = gone(seconds(time - left), seconds(run.arrives_ms - left), i != 0, i + 1 != way->runs.size()) + begun;
            break;
        }
        if (time - run.arrives_ms < run.wait_ms)
        {
            out.moored = true;
            along = run.ends;
            break;
        }
        left = run.arrives_ms + run.wait_ms;
        begun = run.ends;
    }
    auto const place = way->curve.at_distance(along);
    out.at = place.at;
    constexpr float half_turn = 3.1415927F;
    out.facing = place.facing > 0 ? place.facing - half_turn : place.facing + half_turn;
    return out;
}

} // namespace cm::movement
