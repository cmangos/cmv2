// SPDX-License-Identifier: MIT
#include "game/movement/Curve.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>

namespace cm::movement
{

namespace
{

constexpr int lines_a_piece = 20;
constexpr float line = 0.05F;

struct Vector
{
    double x = 0;
    double y = 0;
    double z = 0;
};

using Weights = std::array<double, 4>;

Vector mixed(std::span<Point const, 4> p, Weights const& w) noexcept
{
    Vector out;
    for (std::size_t i = 0; i < 4; ++i)
    {
        out.x += w.at(i) * double{p[i].x};
        out.y += w.at(i) * double{p[i].y};
        out.z += w.at(i) * double{p[i].z};
    }
    return out;
}

// The piece of the curve between the two in the middle, `u` of it done.
Vector on_curve(std::span<Point const, 4> p, double u) noexcept
{
    double const u2 = u * u;
    double const u3 = u2 * u;
    return mixed(p, {-0.5 * u3 + u2 - 0.5 * u, 1.5 * u3 - 2.5 * u2 + 1, -1.5 * u3 + 2 * u2 + 0.5 * u, 0.5 * u3 - 0.5 * u2});
}

// Which way it goes there.
Vector along_curve(std::span<Point const, 4> p, double u) noexcept
{
    double const u2 = u * u;
    return mixed(p, {-1.5 * u2 + 2 * u - 0.5, 4.5 * u2 - 5 * u, -4.5 * u2 + 4 * u + 0.5, 1.5 * u2 - u});
}

double size_of(Vector const& v) noexcept
{
    double const square_xy = v.x * v.x + v.y * v.y;
    return std::sqrt(square_xy + v.z * v.z);
}

Vector between(Vector const& a, Vector const& b) noexcept
{
    return {b.x - a.x, b.y - a.y, b.z - a.z};
}

float length_of(std::span<Point const, 4> p) noexcept
{
    float length = 0;
    float u = 0;
    auto last = on_curve(p, 0);
    for (int i = 0; i < lines_a_piece; ++i)
    {
        u += line;
        auto const next = on_curve(p, u);
        length = static_cast<float>(double{length} + size_of(between(last, next)));
        last = next;
    }
    return length;
}

Point point_of(Vector const& v) noexcept
{
    return {static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)};
}

float facing_of(Vector const& way) noexcept
{
    constexpr double least = 1e-4;
    return way.x * way.x + way.y * way.y > least * least ? static_cast<float>(std::atan2(way.y, way.x)) : 0.0F;
}

} // namespace

Curve::Curve(std::vector<Point> points, bool smooth) : m_points(std::move(points)), m_smooth(smooth)
{
    if (m_points.size() < 4)
        return;
    m_before.reserve(m_points.size() - 2);
    m_before.push_back(0);
    for (std::size_t i = 0; i + 3 < m_points.size(); ++i)
    {
        auto const piece = std::span{m_points}.subspan(i).first<4>();
        float const length = m_smooth ? length_of(piece) : static_cast<float>(distance(piece[1], piece[2]));
        m_before.push_back(m_before.back() + length);
    }
}

Curve Curve::through(std::vector<Point> points)
{
    return {std::move(points), true};
}

Curve Curve::flown(Point const& from, float facing, std::span<Point const> points)
{
    constexpr double same = 1.0 / 36;
    std::vector<Point> all{{from.x - std::cos(facing), from.y - std::sin(facing), from.z}, from};
    all.reserve(points.size() + 3);
    if (!points.empty() && distance(from, points.front()) < same)
        points = points.subspan(1);
    all.insert(all.end(), points.begin(), points.end());
    all.push_back(all.back());
    return {std::move(all), true};
}

Curve Curve::straight(Point const& from, std::span<Point const> points)
{
    std::vector<Point> all{from, from}; // the first and the last bend nothing here
    all.reserve(points.size() + 3);
    all.insert(all.end(), points.begin(), points.end());
    all.push_back(all.back());
    return {std::move(all), false};
}

float Curve::length_before(std::size_t point) const noexcept
{
    if (point <= 1 || m_before.empty())
        return 0;
    return m_before[std::min(point - 1, m_before.size() - 1)];
}

Place Curve::at_distance(float yards) const noexcept
{
    if (m_points.empty())
        return {};
    if (m_before.empty()) // too few points to go anywhere
        return {.at = m_points[std::min<std::size_t>(1, m_points.size() - 1)]};
    float const done = std::clamp(yards, 0.0F, length());
    // The last piece that begins there or before: of those without any length, the one after.
    auto const after = std::upper_bound(m_before.begin(), m_before.end() - 1, done);
    auto const piece = static_cast<std::size_t>(std::max<std::ptrdiff_t>(after - m_before.begin(), 1) - 1);
    auto const p = std::span{m_points}.subspan(piece).first<4>();
    float const long_ = m_before[piece + 1] - m_before[piece];
    double const u = long_ > 0 ? std::min(static_cast<double>((done - m_before[piece]) / long_), 1.0) : 1.0;
    Vector const chord{double{p[2].x} - double{p[1].x}, double{p[2].y} - double{p[1].y}, double{p[2].z} - double{p[1].z}};
    if (!m_smooth)
        return {.at = point_of({p[1].x + u * chord.x, p[1].y + u * chord.y, p[1].z + u * chord.z}), .facing = facing_of(chord)};
    // Where it turns back on itself, the straight way.
    auto const way = along_curve(p, u);
    double const sizes = size_of(way) * size_of(chord);
    double const dot_xy = way.x * chord.x + way.y * chord.y;
    bool const turned = size_of(way) < 0.01 || dot_xy + way.z * chord.z < 0.5 * sizes;
    return {.at = point_of(on_curve(p, u)), .facing = facing_of(turned ? chord : way)};
}

Place Curve::at(std::uint32_t passed_ms, std::uint32_t duration_ms) const noexcept
{
    if (passed_ms >= duration_ms)
        return at_distance(length());
    return at_distance(static_cast<float>(double{length()} * passed_ms / duration_ms));
}

std::vector<std::uint32_t> passing_times(Point const& from, std::span<Point const> points, double speed)
{
    constexpr double most = std::numeric_limits<std::uint32_t>::max();
    std::vector<std::uint32_t> out;
    out.reserve(points.size());
    double passed = 0;
    auto last = from;
    for (auto const& point : points)
    {
        passed = std::min(passed + std::ceil(distance(std::exchange(last, point), point) / speed * 1000), most);
        out.push_back(speed > 0 ? static_cast<std::uint32_t>(passed) : 0U);
    }
    return out;
}

} // namespace cm::movement
