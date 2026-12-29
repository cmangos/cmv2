// SPDX-License-Identifier: MIT
// The centre at work: the supervisor and its services, each a process of the same program (`cm store --data <dir>
// --supervised`).
//
//   start      finds again what still runs (cm::supervise), then starts what is missing in order: the store, the login service,
//              the social service, the map, the relay, the web page, each once the one before is ready (or settled, or after service.start_wait_s); a service an
//              operator stopped (`cm service stop`) stays stopped
//   watch      a crash or a freeze (silence, or the service's watchdog): stopped, then restarted with growing delays; given up
//              after restart.max_failures within restart.window_s (`cm service start` tries again)
//   shutdown   `cm stop`, Ctrl-C, a closed window: the relay, then the map, then the social service, then the login service, then the store, then the web page (it shows the others
//              stop), each told to stop
//              (it drains) and given service.stop_grace_s before it is killed; then the supervisor ends. Holds are kept
//   crash      a supervisor that dies leaves its services running; the next one finds them again
//   history    each service's starts, re-adoptions and ends since the supervisor started (the last `history_size`, in memory),
//              and its restarts (a start after an end)
//   reset      every start of the store is a new era (every lease freed), so it is never started while the login or the social
//              service runs: they are stopped first (reset_grace, then killed), then the ordered start runs, and the login
//              service's launch block carries the era (`centre_reset`) until it is ready: it forgets every session and account
//              lock. A reset comes from the store's first start, its fall (a crash, a freeze, its disk refusing writes: exit code
//              74), or an operator's `cm service start|restart store`; `cm service stop store` alone is refused. Each one is
//              kept in supervisor.db (centre_reset) with its era and cause. The web page has no part in it: it keeps running, and
//              shows it
//   guard      the max_store_falls-th fall within store_fall_window: every service but the web page stopped and held, nothing started again
//              until an administrator says `cm service resume`; kept across restarts
//
// It stops what it launched, and nothing else: a node on another machine is its own supervisor.
//
// Not thread safe: everything runs on one executor.
#pragma once

#include "Database.h"
#include "Notify.h"

#include <cm/admin/Envelope.h>
#include <cm/admin/Services.h>
#include <cm/link/Keys.h>
#include <cm/link/msg/Supervision.h>
#include <cm/log/Log.h>
#include <cm/supervise/LogFollowers.h>
#include <cm/supervise/LogOrders.h>
#include <cm/supervise/ServiceRuntime.h>
#include <cm/supervise/Supervisor.h>

#include <boost/asio/any_io_executor.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/json/array.hpp>
#include <boost/json/object.hpp>

#include <array>
#include <chrono>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cm::centre
{

// The services, in the order they are started.
inline constexpr std::array<link::ProcessKind, 6> start_order{link::ProcessKind::store, link::ProcessKind::login,
    link::ProcessKind::social, link::ProcessKind::map, link::ProcessKind::relay, link::ProcessKind::web};
// Stopped and started again with the store. The relay holds the players' connections and nothing else: it waits for the others. The
// map lets its players go when the store comes back, and goes on.
[[nodiscard]] constexpr bool is_reset_with_the_store(link::ProcessKind kind) noexcept
{
    return kind != link::ProcessKind::web && kind != link::ProcessKind::relay && kind != link::ProcessKind::map;
}

// The place of a service in a table of the services: login 0, store 1, social 2, web 3, relay 4, map 5.
[[nodiscard]] constexpr std::size_t index_of(link::ProcessKind kind) noexcept
{
    return kind == link::ProcessKind::web ? 3 : kind == link::ProcessKind::relay ? 4 : kind == link::ProcessKind::map ? 5 : static_cast<std::size_t>(kind);
}

// The events of a service kept for `status` (its starts and ends since the supervisor started).
inline constexpr std::size_t history_size = 16;

// This many falls of the store within the window, and the centre stops and waits for an administrator.
inline constexpr std::size_t max_store_falls = 3;
inline constexpr std::chrono::seconds store_fall_window{600};
// A reset: how long the social service and the login service have to end before they are killed.
inline constexpr std::chrono::seconds reset_grace{5};

// The child id the supervisor gives a service: fixed (login 1, store 2, social 3, web 4, relay 5, map 6).
[[nodiscard]] constexpr std::uint64_t service_id(link::ProcessKind kind) noexcept
{
    return index_of(kind) + 1;
}

[[nodiscard]] admin::Service service_of(link::ProcessKind kind) noexcept;

struct CentreOptions
{
    std::filesystem::path data_dir;
    std::filesystem::path program; // of the services: this one
    std::string software = "cm";
    cm::log::Log* log = nullptr;
    std::vector<cm::log::Output> outputs; // of this log: those whose level the orders change
    cm::log::Level log_level = cm::log::Level::info;
    const Notify* notify = nullptr;
};

class Centre : public std::enable_shared_from_this<Centre>
{
public:
    [[nodiscard]] static cm::expected<std::shared_ptr<Centre>, std::string> create(
        const boost::asio::any_io_executor& executor, CentreDb& db, CentreOptions options);

    Centre(const Centre&) = delete;
    Centre& operator=(const Centre&) = delete;

    // The supervision link, re-adoption, the default profiles, then the ordered start.
    [[nodiscard]] cm::expected<void, std::string> start();
    // `cm stop`: the ordered stop, then `done` (the supervisor ends). The reply to the order describes it.
    [[nodiscard]] boost::json::object shutdown(std::function<void()> done);
    // No time left for the order (a closed window of Windows): every service that still runs is told to stop now.
    void hurry();
    // The supervisor alone ends: the services keep running.
    void detach();

    // ---- The service domain (Commands.cpp) ----
    [[nodiscard]] admin::Result list() const;
    // The orders that change what is kept are answered once it is written.
    using Answer = std::function<void(admin::Result)>;
    void start_service(link::ProcessKind kind, Answer answer);
    void stop_service(link::ProcessKind kind, Answer answer);
    void restart_service(link::ProcessKind kind, Answer answer);
    // Where each service keeps its database and its log; a new place for a service's database, from its next start (what it
    // holds is moved by the operator, the service stopped). Without a `location`, only the password changes.
    [[nodiscard]] admin::Result storage() const;
    void set_database(link::ProcessKind kind, std::optional<std::string_view> location, std::optional<std::string_view> password, Answer answer);
    // After the guard stopped the centre (too many falls of the store): the whole centre starts again.
    void resume(Answer answer);
    // The supervisor's part of `status`.
    [[nodiscard]] boost::json::object status() const;

    // ---- The log domain (Commands.cpp) ----
    // The log level orders: the supervisor's own log, and each service's over its supervision link (LogLevelSet), without a
    // restart; `order` nothing: their state only (LogLevelQuery, `log status`). `done` gets one entry per target, in
    // their order, once each answered or failed (a service not linked now: an error entry; the others go on).
    void log_levels(std::vector<admin::Service> targets, std::optional<link::msg::LogLevelSet> order,
                    std::function<void(boost::json::array)> done);
    // Following the lines: a console follows these processes at `level` (the supervisor's own lines from its log, the
    // services' over their supervision links, LogFollow and LogLines; a service that restarts is followed again on
    // its new link). `emit` gets the console's events, on this executor. Its id, for unfollow_logs.
    supervise::LogFollowers::ConsoleId follow_logs(std::vector<admin::Service> const& targets, cm::log::Level level,
                                                   supervise::LogFollowers::Emit emit);
    void unfollow_logs(supervise::LogFollowers::ConsoleId console);
    [[nodiscard]] const supervise::LogFollowers& log_followers() const noexcept { return m_followers; }

    // The configured level of the supervisor's log changed.
    void set_log_level(cm::log::Level level) { m_log_orders->set_configured(level); }

    [[nodiscard]] bool shutting_down() const noexcept { return m_shutdown.has_value(); }

private:
    // A service's supervision link opened (`link`) or closed (null): its lines are followed on it.
    void on_service_link(std::uint64_t id, link::Connection* link);
    struct Service
    {
        // A start (`launching`: launched, or re-adopted), or an end (`stopped`, `crashed`).
        struct Event
        {
            std::chrono::system_clock::time_point at;
            link::ProcessState state = link::ProcessState::launching;
            std::uint32_t pid = 0;
            std::int32_t exit_code = 0; // an end's: >= 0 the exit status, < 0 minus the signal
            std::string detail;
        };

        link::ProcessKind kind = link::ProcessKind::login;
        bool held = false;           // stopped by an operator
        bool given_up = false;       // too many failures: waits for `service start`
        bool restart_after = false;  // `service restart`: start again once stopped
        std::uint32_t failures = 0;  // since the supervisor started
        std::uint32_t restarts = 0;  // starts after an end, since the supervisor started
        std::deque<Event> history;   // the last history_size, oldest first
        std::optional<link::msg::ProcessStatus> last;
        std::chrono::system_clock::time_point since = std::chrono::system_clock::now();
        std::string_view link; // "local", "network": its supervision link; empty: none now
        std::string refusal; // why it could not be started, if it could not
    };

    struct Shutdown
    {
        std::size_t next = 0; // in the reverse of start_order
        std::optional<std::chrono::steady_clock::time_point> deadline;
        std::function<void()> done;
        std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
    };

    // A reset of the centre in progress.
    struct Reset
    {
        std::uint64_t era = 0;
        bool stops = false;    // something ran when it began
        bool starting = false; // every service ended: the ordered start runs
        std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
    };

    // A reset (a fall of the store, within the guard's window; or the last one).
    struct Fall
    {
        std::uint64_t era = 0;
        std::int64_t at = 0; // Unix seconds
        std::string cause;
        bool fall = true;
    };

    Centre(const boost::asio::any_io_executor& executor, CentreDb& db, CentreOptions options);

    void set_held(std::vector<link::ProcessKind> kinds, bool held, CentreDb::Change change, Answer answer, std::function<admin::Result()> then);
    [[nodiscard]] admin::Result start_now(link::ProcessKind kind);
    [[nodiscard]] admin::Result stop_now(link::ProcessKind kind);
    [[nodiscard]] admin::Result restart_now(link::ProcessKind kind);
    [[nodiscard]] admin::Result resume_now(std::int64_t now);
    // Nobody waits for it; an error is logged.
    void note(std::string what, CentreDb::Change change);
    // The time while the supervisor watched (cm/supervise/WatchClock.h): that of the services to start and to end.
    [[nodiscard]] std::chrono::steady_clock::time_point watch_time() const;

    [[nodiscard]] cm::expected<void, std::string> load_falls();
    void store_fell(std::string cause);
    // A new era (recorded), then the reset: the store's first start, or an operator's start or restart of it.
    void new_era(std::string cause);
    void begin_reset(std::uint64_t era);
    void advance_reset();
    void halt(std::uint64_t era);
    void prune_falls(std::int64_t now);
    [[nodiscard]] boost::json::object describe_reset() const;

    [[nodiscard]] cm::expected<void, std::string> load_keys();
    [[nodiscard]] cm::expected<void, std::string> set_profiles();
    [[nodiscard]] cm::expected<void, std::string> prepare_launch(const supervise::ChildRecord& child,
                                                                 supervise::LaunchInfo& block);
    [[nodiscard]] std::filesystem::path log_dir() const;
    [[nodiscard]] cm::expected<supervise::Storage, std::string> storage_of_service(link::ProcessKind kind) const;
    void on_status(const link::msg::ProcessStatus& status);
    void after_status(link::ProcessKind kind);
    [[nodiscard]] cm::expected<std::uint32_t, std::string> launch(Service& service);
    [[nodiscard]] bool running(link::ProcessKind kind) const;
    [[nodiscard]] bool settled(const Service& service) const;
    void advance_start();
    void advance_shutdown();
    void arm(std::chrono::milliseconds delay);
    void tell_manager() const;
    [[nodiscard]] Service& service(link::ProcessKind kind);
    [[nodiscard]] const Service& service(link::ProcessKind kind) const;
    [[nodiscard]] boost::json::object describe(const Service& service) const;

    boost::asio::any_io_executor m_executor;
    CentreDb& m_db;
    CentreOptions m_options;
    cm::log::Log& m_log;
    supervise::Settings m_supervision;
    std::chrono::seconds m_start_wait{60};
    std::chrono::seconds m_stop_grace{40};
    link::KeyPair m_own_key;
    supervise::Directory m_directory;
    std::array<link::Fingerprint, start_order.size()> m_client_keys{}; // by index_of
    std::shared_ptr<supervise::Supervisor> m_supervisor;
    std::shared_ptr<supervise::LogOrders> m_log_orders; // the supervisor's own log
    supervise::LogFollowers m_followers;                // the consoles that follow lines
    std::array<Service, start_order.size()> m_services; // by index_of
    boost::asio::steady_timer m_timer;
    std::size_t m_start_next = 0; // in start_order; its end: the start sequence is over
    std::optional<std::chrono::steady_clock::time_point> m_start_deadline;
    std::optional<Shutdown> m_shutdown;
    std::chrono::steady_clock::time_point m_started = std::chrono::steady_clock::now();
    std::int64_t m_started_at = unix_now();
    bool m_detached = false;
    std::optional<Reset> m_reset;
    std::uint64_t m_era = 0;                    // the last fall's (0: none ever)
    std::uint64_t m_resets = 0;                 // resets begun since the supervisor started
    std::optional<std::uint64_t> m_login_reset; // in the login service's launch block until it is ready
    std::optional<std::uint64_t> m_redo;        // a reset found unfinished at start: begun again
    std::deque<Fall> m_falls;                   // within store_fall_window, since the last resume
    std::optional<Fall> m_last;                 // the last reset, whatever its cause
    std::int64_t m_guard_from = 0;              // the last resume (Unix seconds): earlier falls do not count
    bool m_halted = false;                      // the guard stopped everything: waits for `service resume`
};

} // namespace cm::centre
