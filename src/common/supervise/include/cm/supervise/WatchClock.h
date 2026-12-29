// SPDX-License-Identifier: MIT
// The time during which a supervisor watched. Its thread may be held (a disk that blocks, a machine that slept or is too busy):
// nothing is heard meanwhile, and what the processes said waits. That time is not theirs: a process is given its delays, and found
// silent, on this clock, which goes on as the steady one, but by `step` at most between two looks.
//
// So a supervisor that is always late still sees a freeze, later. Not thread safe, but for its copies in one thread.
#pragma once

#include <algorithm>
#include <chrono>
#include <optional>

namespace cm::supervise
{

class WatchClock
{
public:
    using Clock = std::chrono::steady_clock;

    explicit WatchClock(Clock::duration step, Clock::time_point real = Clock::now()) noexcept : m_step(step), m_looked(real) {}

    // Looked at often: at each tick of the supervisor, at least.
    [[nodiscard]] Clock::time_point now(Clock::time_point real = Clock::now()) noexcept
    {
        auto const since = real - m_looked;
        m_looked = std::max(m_looked, real);
        if (since > m_step)
        {
            m_late += since - m_step;
            m_held_until = real;
        }
        return m_looked - m_late;
    }
    // When it was last held for longer than a step: the end of it.
    [[nodiscard]] std::optional<Clock::time_point> held_until() const noexcept { return m_held_until; }

private:
    Clock::duration m_step;
    Clock::time_point m_looked;
    Clock::duration m_late{};
    std::optional<Clock::time_point> m_held_until;
};

} // namespace cm::supervise
