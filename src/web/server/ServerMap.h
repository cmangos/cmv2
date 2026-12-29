// SPDX-License-Identifier: MIT
// What the page draws: the services, their databases, the way in of the game clients and the links between them, from what each
// service said of itself. Only what is named here goes to the page.
//
//     {"period_ms": 2000,
//      "supervisor": {"answer": "fresh", "state": "ready", "pid", "memory_kb", "uptime", "version", "reset": {...}},
//      "services": [{"name": "login", "answer": "fresh", "state": "ready", "memory_kb", "uptime", "restarts", "history": [...]...}],
//      "databases": [{"owner": "store", "path": "/srv/store.db", "engine": "SQLite", "health": "healthy", "waiting": 0,
//                     "per_second": 12.5, "commit_us_p50", "commit_us_p99", "realms": [{"realm": 1, "ready": true}]...}],
//      "clients": {"address", "port", "open", "waiting", "logins", "per_second"...},
//      "login_store": "up", "login_relay": "up", "relay_map": "up"}
//
// A number that nobody gave is absent, never zero. "answer": fresh, silent (it runs and does not answer) or away.
#pragma once

#include "web/server/Watch.h"

#include <boost/json/object.hpp>

#include <chrono>
#include <cstdint>
#include <map>
#include <optional>
#include <string>

namespace cm::web
{

class ServerMap
{
public:
    explicit ServerMap(std::chrono::milliseconds period) : m_period(period) {}

    // One round. It remembers the counters: a speed is the difference between two answers of the same process.
    [[nodiscard]] boost::json::object draw(AllSeen const& seen);

private:
    struct Counter
    {
        std::int64_t pid = 0;
        std::int64_t value = 0;
        std::chrono::steady_clock::time_point at;
        std::optional<double> speed;
    };
    // Per second; nothing at first, and after a restart.
    [[nodiscard]] std::optional<double> speed(std::string const& name, Seen const& seen, std::int64_t value);
    [[nodiscard]] boost::json::array databases(AllSeen const& seen);

    std::chrono::milliseconds m_period;
    std::map<std::string, Counter> m_counters;
};

} // namespace cm::web
