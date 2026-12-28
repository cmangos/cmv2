// SPDX-License-Identifier: MIT
#include "CloseWatch.h"

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <utility>

#include <windows.h>

namespace cm::centre
{

namespace
{

struct State
{
    std::mutex mutex;
    std::condition_variable changed;
    std::function<void()> on_close;
    std::function<void()> on_urgent;
    bool watching = false;
};

State& state()
{
    static State one;
    return one;
}

BOOL WINAPI on_event(DWORD event)
{
    if (event != CTRL_CLOSE_EVENT && event != CTRL_LOGOFF_EVENT && event != CTRL_SHUTDOWN_EVENT)
        return FALSE; // Ctrl-C, Ctrl-Break: signals
    auto& s = state();
    std::unique_lock lock{s.mutex};
    auto const over = [&s] { return !s.watching; };
    if (over())
        return FALSE;
    s.on_close();
    if (!s.changed.wait_for(lock, std::chrono::seconds{3}, over))
    {
        s.on_urgent();
        s.changed.wait(lock, over); // the system ends us when it has waited enough
    }
    return TRUE;
}

} // namespace

CloseWatch::CloseWatch(std::function<void()> on_close, std::function<void()> on_urgent)
{
    auto& s = state();
    {
        std::lock_guard const lock{s.mutex};
        s.on_close = std::move(on_close);
        s.on_urgent = std::move(on_urgent);
        s.watching = true;
    }
    ::SetConsoleCtrlHandler(&on_event, TRUE); // called before those that are there already
}

CloseWatch::~CloseWatch()
{
    auto& s = state();
    {
        std::lock_guard const lock{s.mutex};
        s.watching = false;
        s.on_close = nullptr;
        s.on_urgent = nullptr;
    }
    s.changed.notify_all();
}

} // namespace cm::centre
