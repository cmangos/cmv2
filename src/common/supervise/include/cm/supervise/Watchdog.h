// SPDX-License-Identifier: MIT
// The application watchdog of a supervised process: a heartbeat proves its link is alive, not that it works.
//
// Each working thread takes a Watch with the longest silence it may keep, and pets it as it makes progress (each loop
// of a world update, each batch of a writer...). A thread that waits for work must wake up to pet it within its limit.
// check() names a watch that went silent too long; SupervisedLink::watch() calls it periodically, and on the first
// stuck thread reports `not_ready` (cause `stuck`) to the supervisor, which treats the process as frozen: it stops it
// (gracefully, then killed) and handles the end like a crash. Being stuck is final: the report stays.
//
//     auto watchdog = std::make_shared<Watchdog>();
//     auto world = watchdog->watch("world update", 10s);  // handed to the world thread
//     while (running) { update(); world.pet(); }
//     supervised->watch(watchdog);                        // SupervisedLink
//
// Thread safe; pet() is one relaxed atomic store. A Watch may outlive its Watchdog (it then watches nothing).
#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace cm::supervise
{

class Watchdog
{
public:
    using Clock = std::chrono::steady_clock;

    // A watched thread. Movable; it stops being watched when it is destroyed (a thread that ends).
    class Watch
    {
    public:
        Watch() = default;
        Watch(Watch&&) noexcept = default;
        Watch& operator=(Watch&& other) noexcept;
        Watch(const Watch&) = delete;
        Watch& operator=(const Watch&) = delete;
        ~Watch();

        // "Still making progress."
        void pet() noexcept;

    private:
        friend class Watchdog;
        struct Entry
        {
            std::string name;
            std::chrono::milliseconds limit{0};
            std::atomic<Clock::rep> last{0}; // Clock ticks of the last pet
            std::atomic<bool> active{true};
        };

        explicit Watch(std::shared_ptr<Entry> entry) noexcept : m_entry(std::move(entry)) {}

        std::shared_ptr<Entry> m_entry;
    };

    struct Stuck
    {
        std::string name;
        std::chrono::milliseconds silent{0};
        std::chrono::milliseconds limit{0};
    };

    Watchdog() = default;
    Watchdog(const Watchdog&) = delete;
    Watchdog& operator=(const Watchdog&) = delete;

    // A new watch, petted now.
    [[nodiscard]] Watch watch(std::string name, std::chrono::milliseconds limit);

    // The watch silent for longest beyond its limit, if any. Forgets the watches destroyed since.
    [[nodiscard]] std::optional<Stuck> check(Clock::time_point now = Clock::now());
    // Watches alive.
    [[nodiscard]] std::size_t size() const;

private:
    mutable std::mutex m_mutex;
    std::vector<std::shared_ptr<Watch::Entry>> m_entries;
};

} // namespace cm::supervise
