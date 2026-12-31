// SPDX-License-Identifier: MIT
// A path that the server gives to a unit (SMSG_MONSTER_MOVE): in straight lines from point to point, or a smooth curve by all of them (a Catmull-Rom),
// for who flies. The client makes it by itself, from where the unit is; the server, that says nothing more of it until the end, makes the same to know
// where it is.
//
// As the client has it, all of its length is gone along in all of its time, at one speed; the length of a piece of a curve is that of 20 short lines, and
// within a piece it goes as if the curve were even.
#pragma once

#include "game/movement/Point.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace cm::movement
{

struct Place
{
    Point at;
    float facing = 0; // where it goes; 0 when that is straight up or down
};

class Curve
{
public:
    Curve() = default; // no path: always at its beginning
    // From where it is, by all these points, the last its end. `facing`: how it stood when it left; its curve begins that way.
    [[nodiscard]] static Curve flown(Point const& from, float facing, std::span<Point const> points);
    [[nodiscard]] static Curve straight(Point const& from, std::span<Point const> points);
    // By all these points but the first and the last, which only bend it.
    [[nodiscard]] static Curve through(std::vector<Point> points);

    [[nodiscard]] float length() const noexcept { return m_before.empty() ? 0.0F : m_before.back(); } // in yards
    [[nodiscard]] float length_before(std::size_t point) const noexcept; // of those given to through(): how far it is along the way; the second: 0
    [[nodiscard]] Place at_distance(float yards) const noexcept;         // from its beginning; past its end: its end
    [[nodiscard]] Place at(std::uint32_t passed_ms, std::uint32_t duration_ms) const noexcept;

private:
    Curve(std::vector<Point> points, bool smooth);

    std::vector<Point> m_points; // one before the first and one after the last too
    std::vector<float> m_before; // by point from the second to the one before the last: how far it is along the way
    bool m_smooth = false;
};

// When a unit passes each of these points, in ms, at this speed in yards a second: the last is how long it takes. From point to point in straight lines,
// even for a curve, each line to the millisecond above: as the official servers counted it.
[[nodiscard]] std::vector<std::uint32_t> passing_times(Point const& from, std::span<Point const> points, double speed);

} // namespace cm::movement
