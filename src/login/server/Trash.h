// SPDX-License-Identifier: MIT
// Erases the accounts whose time in the trash is over, or that an administrator wants gone (db/Trash.h): one after the other, by itself.
//
//   1. those that are old enough are marked, on the disk
//   2. nobody plays with it any more: its session is closed first
//   3. the store erases its characters on every realm, and says when nothing is left
//   4. only then its row goes, with its bans and its logons
//
// What fails (no store, a realm whose database does not answer, a character still in the world) is tried again, and holds back this
// account only. After a fall, of this service or of the store, it begins again at 2: what is done already is not done twice.
//
// On the control thread, but why_still_there().
#pragma once

#include "login/db/Trash.h"
#include "login/server/Disk.h"

#include <cm/bytes/Expected.h>
#include <cm/log/Log.h>
#include <cm/store/Writer.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace cm::login
{

struct TrashTimes
{
    std::chrono::milliseconds look{60'000}; // for those that are old enough
    std::chrono::milliseconds again{5'000}; // what failed
};

class Trash
{
public:
    using Erased = cm::expected<std::uint32_t, std::string>; // how many characters; or why not yet
    struct Handlers
    {
        std::function<std::int64_t()> now;  // Unix time
        std::function<std::int64_t()> days; // how long an account stays there
        std::function<bool(std::uint32_t account)> plays;
        std::function<bool()> store_is_there;
        // Its characters, on every realm. Answered once.
        std::function<void(std::uint32_t account, std::function<void(Erased const&)>)> erase_characters;
    };

    Trash(Disk& disk, store::Executor here, cm::log::Log& log, TrashTimes times, Handlers handlers);
    Trash(Trash const&) = delete;
    Trash& operator=(Trash const&) = delete;
    ~Trash() = default;

    void look(); // about once a second
    void soon(); // some were marked just now
    void stop() { m_stopped = true; }
    // From any thread; empty: nothing to say.
    [[nodiscard]] std::string why_still_there(std::int64_t account) const;

private:
    using Clock = std::chrono::steady_clock;

    void found(std::vector<db::Leaving> leaving);
    void next();
    void remove(db::Leaving const& account, std::uint32_t characters);
    void not_yet(db::Leaving const& account, std::string const& why);
    void end();

    Disk& m_disk;
    store::Executor m_here;
    cm::log::Log& m_log;
    TrashTimes const m_times;
    Handlers m_handlers;
    std::vector<db::Leaving> m_leaving; // of this round
    std::size_t m_at = 0;
    bool m_under_way = false;
    bool m_asked = false; // for another round, during this one
    bool m_failed = false;
    bool m_said_no_store = false;
    bool m_stopped = false;
    Clock::time_point m_next{};
    mutable std::mutex m_mutex;
    std::map<std::int64_t, std::string> m_why; // under the mutex
};

} // namespace cm::login
