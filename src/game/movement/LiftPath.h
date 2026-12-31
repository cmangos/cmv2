// SPDX-License-Identifier: MIT
// The way of an elevator, or of a tram: where it is around the place it was put at, by the clock that the whole realm shares. It goes from step to step in
// straight lines, and starts again after the last one. The clients work it out by themselves from the time they are told when it is created, and are never
// told anything more.
//
// Not here: an elevator that waits for an order (GAMEOBJECT_LEVEL is not 0; in raids), and one that turns on itself on its way (a few of 3.3.5a).
#pragma once

#include "game/movement/Point.h"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace cm::movement
{

struct LiftStep
{
    std::uint32_t time_ms = 0;
    Point offset; // from where it is put, before it is turned as the elevator is

    friend bool operator==(LiftStep const&, LiftStep const&) = default;
};

class LiftPath
{
public:
    LiftPath() = default; // it stays where it is
    explicit LiftPath(std::vector<LiftStep> steps); // in any order

    [[nodiscard]] std::uint32_t period_ms() const noexcept { return m_steps.empty() ? 0 : m_steps.back().time_ms; } // 0: it does not move
    [[nodiscard]] Point offset_at(std::uint32_t clock_ms) const noexcept;

private:
    std::vector<LiftStep> m_steps;
};

// `offset` turned as the elevator is: x, y, z and w of its rotation (GAMEOBJECT_ROTATION; 3.3.5a: GAMEOBJECT_PARENTROTATION), of length 1.
[[nodiscard]] Point turned(std::array<float, 4> const& rotation, Point const& offset) noexcept;

} // namespace cm::movement
