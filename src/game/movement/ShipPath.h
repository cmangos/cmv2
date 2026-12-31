// SPDX-License-Identifier: MIT
// The way of a ship or a zeppelin, from map to map, by the clock that the whole realm shares: it gains speed after a stop, loses it before the next, and
// starts again at the end. The clients work it out by themselves, from the same points and the time they are told when it is created, and are never told
// anything more: this counts as they do, to the millisecond, or its passengers would little by little be elsewhere.
//
// They rock a ship on the water besides (3.3.5a; one of 2.4.3): up to a yard, not here.
#pragma once

#include "game/movement/Curve.h"
#include "game/movement/Point.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace cm::movement
{

struct ShipNode
{
    std::uint32_t map = 0;
    Point at;
    bool leaps = false; // from there to the next at once
    bool stops = false;
    std::uint32_t wait_ms = 0; // when it stops

    friend bool operator==(ShipNode const&, ShipNode const&) = default;
};

class ShipPath
{
public:
    // A part of its way without a leap: at the end of each it is, at once, at the beginning of the next.
    struct Leg
    {
        std::uint32_t map = 0;
        std::uint32_t start_ms = 0;
        std::uint32_t end_ms = 0;
    };
    struct Ship
    {
        std::size_t leg = 0;
        std::uint32_t map = 0;
        Point at{};
        float facing = 0; // of the thing: it goes backwards, for its clients
        bool moored = false;
    };

    ShipPath() = default; // nowhere
    // In yards a second, and a second more. Of a speed or an acceleration that is none: nowhere.
    ShipPath(std::span<ShipNode const> nodes, float speed, float acceleration);

    [[nodiscard]] std::uint32_t period_ms() const noexcept { return m_ways.empty() ? 0 : m_ways.back().leg.end_ms; } // 0: nowhere
    [[nodiscard]] std::size_t legs() const noexcept { return m_ways.size(); }
    [[nodiscard]] Leg leg(std::size_t which) const { return m_ways.at(which).leg; }
    [[nodiscard]] std::size_t leg_at(std::uint32_t clock_ms) const noexcept; // cheaper than at(). Nowhere: 0, of none
    [[nodiscard]] Ship at(std::uint32_t clock_ms) const noexcept;
    struct Stop // by the clock of its path, below period_ms()
    {
        std::uint32_t arrives_ms = 0;
        std::uint32_t leaves_ms = 0;
    };
    [[nodiscard]] std::vector<Stop> stops() const; // in the order of its way

private:
    struct Run // from a stop, or the beginning, to the next, or the end
    {
        std::uint32_t arrives_ms = 0;
        std::uint32_t wait_ms = 0;
        float ends = 0; // how far that is on the leg
    };
    struct Way
    {
        Leg leg;
        Curve curve;
        std::vector<Run> runs;
    };

    [[nodiscard]] std::uint32_t time_from_one_stop(float yards) const noexcept; // or to one
    [[nodiscard]] std::uint32_t time_between_stops(float yards) const noexcept;
    [[nodiscard]] float gone(float passed, float all, bool from_stop, bool to_stop) const noexcept; // in seconds

    float m_speed = 0;
    float m_acceleration = 0;
    std::vector<Way> m_ways;
};

} // namespace cm::movement
