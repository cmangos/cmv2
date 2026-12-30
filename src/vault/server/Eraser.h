// SPDX-License-Identifier: MIT
// What is erased for good (Erase.h), a few characters at a time so that nobody who plays waits for it:
//
//   the characters deleted long ago   looked for every now and then, on every realm
//   those of an account               when the login service asks, on every realm, then what its client kept here (ClientData.h). It is answered `done` once nothing of it is left
//                                     on any disk; until then it asks again, and what is done already is not done twice
//
// A realm whose database does not answer waits: its characters go when it is back, and the account until then. On the control thread.
#pragma once

#include "vault/db/Erase.h"
#include "vault/server/Bases.h"

#include <cm/link/msg/StoreCentre.h>
#include <cm/log/Log.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace cm::vault
{

class Eraser
{
public:
    struct Handlers
    {
        std::function<std::int64_t()> now; // Unix time
        std::function<std::int64_t()> days; // how long a deleted character can be given back
        std::function<bool(std::uint32_t account)> plays; // a session of it is open
        std::function<void(std::uint32_t account, std::function<void(bool)>)> send_away; // Holders::send_away
        std::function<void(std::int64_t realm, Echo const&)> on_echo;
        std::function<void(std::int64_t realm, std::int64_t account, std::int64_t count)> on_count;
    };

    Eraser(Bases& bases, cm::log::Log& log, std::chrono::milliseconds look_every, Handlers handlers);
    Eraser(Eraser const&) = delete;
    Eraser& operator=(Eraser const&) = delete;
    ~Eraser() = default;

    void account(std::uint32_t account, std::function<void(link::msg::AccountErased)> done);
    void tick(); // about once a second
    void stop();

private:
    using Clock = std::chrono::steady_clock;
    // Those of an account, one realm after the other.
    struct Work
    {
        std::uint32_t account = 0;
        std::vector<RealmState> realms;
        std::size_t at = 0;
        link::msg::AccountErased answer;
        std::function<void(link::msg::AccountErased)> done;
    };
    void next(std::shared_ptr<Work> const& work);
    void forget_client(std::shared_ptr<Work> const& work);
    void end(std::shared_ptr<Work> const& work);
    // Those deleted long ago, of a realm.
    struct Pass
    {
        std::int64_t realm = 0;
        std::int64_t before = 0;
        LookedAt after{};
        std::size_t characters = 0;
        std::vector<Damaged> damaged{};
    };
    void look(std::int64_t realm);
    void clear(std::shared_ptr<Pass> const& pass);

    Bases& m_bases;
    cm::log::Log& m_log;
    std::chrono::milliseconds const m_look_every;
    Handlers m_handlers;
    std::set<std::uint32_t> m_accounts; // under way
    std::set<std::int64_t> m_realms;    // whose pass is under way
    std::map<std::int64_t, std::set<std::int64_t>> m_damaged; // by realm: those already said
    Clock::time_point m_look_at{};
    bool m_stopped = false;
};

} // namespace cm::vault
