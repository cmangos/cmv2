// SPDX-License-Identifier: MIT
// A place, in yards: on a map, or on what carries it.
#pragma once

#include <cmath>

namespace cm::movement
{

struct Point
{
    float x = 0;
    float y = 0;
    float z = 0;

    friend bool operator==(Point const&, Point const&) = default;
};

[[nodiscard]] inline double distance(Point const& a, Point const& b) noexcept
{
    double const dx = double{b.x} - double{a.x};
    double const dy = double{b.y} - double{a.y};
    double const dz = double{b.z} - double{a.z};
    double const square_xy = dx * dx + dy * dy;
    return std::sqrt(square_xy + dz * dz);
}

} // namespace cm::movement
