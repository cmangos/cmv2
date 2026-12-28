// SPDX-License-Identifier: MIT
// The supervisor's own watchdog. Its one thread runs everything (the supervision of the services, the commands): held somewhere,
// nothing is supervised any more. A timer on that thread marks every second; a thread of its own checks the mark, and says when
// none came for `limit`, every `limit` while it lasts, and once more when it is back. On Linux, it says where the thread is held.
#pragma once

#include <cm/log/Log.h>

#include <boost/asio/io_context.hpp>
#include <boost/asio/steady_timer.hpp>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>

namespace cm::centre
{

class SelfWatch
{
public:
    using Clock = std::chrono::steady_clock;

    // Made on the thread that runs `io`.
    SelfWatch(boost::asio::io_context& io, cm::log::Log& log, std::chrono::milliseconds limit);
    SelfWatch(SelfWatch const&) = delete;
    SelfWatch& operator=(SelfWatch const&) = delete;
    ~SelfWatch();

private:
    void arm();
    void watch();
    [[nodiscard]] std::string where() const;

    boost::asio::steady_timer m_timer;
    cm::log::Log& m_log;
    std::chrono::milliseconds m_limit;
    std::chrono::milliseconds m_period; // of the marks, and of the checks
    long m_thread_id = 0;
    std::atomic<Clock::rep> m_last{0};
    std::mutex m_mutex;
    std::condition_variable m_wake;
    bool m_stop = false;
    std::thread m_thread;
};

} // namespace cm::centre
