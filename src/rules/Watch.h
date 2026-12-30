// SPDX-License-Identifier: MIT
// Reads the rules for who plays by them, on a thread of its own: at the start, then whenever somebody changed them. Who keeps them may not have
// made their database yet, or be gone: what was read last holds, and before that the original game.
#pragma once

#include "rules/Database.h"

#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace cm::rules
{

class Watch
{
public:
    struct Handlers // on its thread
    {
        std::function<void(std::vector<Change>)> on_changes;
        std::function<void(std::string const&)> on_trouble{}; // once, until it goes well again
    };
    Watch(store::Place place, std::chrono::milliseconds every, Handlers handlers);
    Watch(Watch const&) = delete;
    Watch& operator=(Watch const&) = delete;
    ~Watch();

private:
    void run();

    store::Place m_place;
    std::chrono::milliseconds m_every;
    Handlers m_handlers;
    std::mutex m_mutex;
    std::condition_variable m_wake;
    bool m_ends = false;
    std::thread m_thread; // last
};

} // namespace cm::rules
