// SPDX-License-Identifier: MIT
#include "SelfWatch.h"

#include <algorithm>
#include <format>
#include <fstream>

#ifdef __linux__
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace cm::centre
{

SelfWatch::SelfWatch(boost::asio::io_context& io, cm::log::Log& log, std::chrono::milliseconds limit)
    : m_timer(io), m_log(log), m_limit(limit), m_period(std::min(limit / 4, std::chrono::milliseconds{1000}))
{
#ifdef __linux__
    m_thread_id = ::syscall(SYS_gettid);
#endif
    m_last = Clock::now().time_since_epoch().count();
    arm();
    m_thread = std::thread{[this] { watch(); }};
}

SelfWatch::~SelfWatch() // NOLINT(bugprone-exception-escape): a mutex or a thread that fails here is the end
{
    {
        std::lock_guard const lock{m_mutex};
        m_stop = true;
    }
    m_wake.notify_one();
    m_thread.join();
    m_timer.cancel();
}

void SelfWatch::arm()
{
    m_timer.expires_after(m_period);
    m_timer.async_wait([this](boost::system::error_code const& error) {
        if (error)
            return;
        m_last = Clock::now().time_since_epoch().count();
        arm();
    });
}

std::string SelfWatch::where() const
{
#ifdef __linux__
    // What the kernel says of the thread: what it waits for, and the number of its system call.
    auto const word = [this](char const* name) {
        std::ifstream in{std::format("/proc/self/task/{}/{}", m_thread_id, name)};
        std::string text;
        in >> text;
        return text.empty() ? std::string{"?"} : text;
    };
    return std::format(" (it is held at {}, system call {})", word("wchan"), word("syscall"));
#else
    static_cast<void>(m_thread_id);
    return {};
#endif
}

void SelfWatch::watch()
{
    std::unique_lock lock{m_mutex};
    bool held = false;
    auto next_report = Clock::now();
    while (!m_wake.wait_for(lock, m_period, [this] { return m_stop; }))
    {
        auto const now = Clock::now();
        auto const silent = now - Clock::time_point{Clock::duration{m_last.load()}};
        if (silent >= m_limit && now >= next_report)
        {
            held = true;
            next_report = now + m_limit;
            m_log.error("the supervisor's thread has not run for {} ms: nothing is supervised meanwhile{}",
                std::chrono::duration_cast<std::chrono::milliseconds>(silent).count(), where());
        }
        else if (held && silent < 2 * m_period)
        {
            held = false;
            m_log.warning("the supervisor's thread runs again");
        }
    }
}

} // namespace cm::centre
