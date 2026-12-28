// SPDX-License-Identifier: MIT
// The supervised process's side of its link to its supervisor (a node, or the supervisor for the centre's services): what a
// process does with its launch block (LaunchInfo.h).
//
//   - connects to the supervisor named by its first identity, with that identity's key pair (generated at start,
//     kept in memory for the life of the process), presenting the one-time token until the key is pinned;
//   - reports its state with ProcessStatus (loading, ready, not_ready with a cause, stopping: the supervisor adds
//     pid, memory and keys) on every change, and again after every reconnection (full resync);
//   - obeys ProcessStop: acknowledges it (CommandAck), then calls on_stop once; the process must stop cleanly within
//     the grace, or its supervisor kills it;
//   - with watch(), checks its Watchdog: the first stuck thread is reported as `not_ready` (cause `stuck`),
//     for good, and the supervisor treats the process as frozen;
//   - when the link drops (the supervisor restarts, says Goodbye, or goes silent), reconnects for ever (a
//     Reconnector: 250 ms doubling up to 5 s, ±25 % jitter): a process outlives its supervisor, which re-adopts it.
//     Before each attempt, the port file the block names (`port_file`, PortFile.h) gives the supervisor's port: one
//     that had to move is followed. Only Goodbye(revoked) ends the link for good: on_stop(kill, 0).
//
//     auto info = LaunchInfo::parse(read_stdin());
//     auto key = KeyPair::generate();                           // the first identity's
//     auto link = SupervisedLink::create(io.get_executor(), *info, *make_tls_context(*key), {.software = "the map"});
//     link->on_stop([&](StopMode, std::chrono::milliseconds grace) { world.stop(grace); });
//     link->start();
//     link->set_state(ProcessState::loading);
//     ... load ...
//     link->set_state(ProcessState::ready);
//
// A second identity (a relay and a map in one process) is not enrolled with the supervisor yet: its key is not
// reported. Thread safe: set_state, watch, close and the views may be called from any thread; set the handlers before
// start().
#pragma once

#include <cm/link/Reconnector.h>
#include <cm/link/msg/Supervision.h>
#include <cm/supervise/LaunchInfo.h>
#include <cm/supervise/Watchdog.h>

#include <boost/asio/any_io_executor.hpp>
#include <boost/asio/steady_timer.hpp>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>

namespace cm::supervise
{

class LogOrders; // LogOrders.h

// How this process reaches the others: what its block says.
[[nodiscard]] link::Transport transport_of(const LaunchInfo& info) noexcept;

class SupervisedLink : public std::enable_shared_from_this<SupervisedLink>
{
public:
    struct Options
    {
        link::Timing timing; // handshake, own silence limit; the heartbeat interval is the supervisor's
        std::string software = "cm process";
        std::chrono::milliseconds first_delay{250};
        std::chrono::milliseconds max_delay{5'000};
        std::optional<std::uint64_t> seed; // a fixed seed for the reconnection jitter (tests)
        std::shared_ptr<LogOrders> log_orders; // answers the orders of the supervisor to the log; none: not answered
    };

    using StopHandler = std::function<void(link::StopMode mode, std::chrono::milliseconds grace)>;
    using ConnectionHandler = std::function<void(bool connected)>;

    // `tls`: the key pair of the block's first identity. Fails if the block has no identity.
    [[nodiscard]] static cm::expected<std::shared_ptr<SupervisedLink>, std::string> create(
        const boost::asio::any_io_executor& executor, LaunchInfo info, link::TlsContext tls, Options options);

    SupervisedLink(const SupervisedLink&) = delete;
    SupervisedLink& operator=(const SupervisedLink&) = delete;
    ~SupervisedLink();

    // Set the handlers before start(). They run on the link's strand.
    void on_stop(StopHandler handler) { m_on_stop = std::move(handler); }
    void on_connection(ConnectionHandler handler) { m_on_connection = std::move(handler); }

    void start();
    // Reported now if connected, and after every reconnection. Once stuck, only `stopping` replaces the report.
    void set_state(link::ProcessState state, link::NotReadyCause cause = link::NotReadyCause::none,
                   std::string detail = {});
    // Waits until the last state set was handed to the link (a process that ends at once would close it before it is even
    // open, and nobody would know why). False after `timeout`. Not on the link's own thread.
    [[nodiscard]] bool wait_reported(std::chrono::milliseconds timeout);
    // Checks the watchdog every `period` from now on (it must stay alive as long as this link).
    void watch(std::shared_ptr<Watchdog> watchdog, std::chrono::milliseconds period = std::chrono::seconds{1});
    // Ends the link for good: Goodbye(shutdown) to the supervisor, no more reconnection; cut 2 s later if it is still
    // closing (a supervisor that stopped reading).
    void close();

    [[nodiscard]] bool connected() const;
    [[nodiscard]] bool stuck() const noexcept { return m_stuck.load(); }
    [[nodiscard]] link::ProcessState state() const;
    [[nodiscard]] const LaunchInfo& info() const noexcept { return m_info; }
    // The link's counters, reconnections included.
    [[nodiscard]] link::LinkStats stats() const;

private:
    SupervisedLink(const boost::asio::any_io_executor& executor, LaunchInfo info);

    void on_connected(const std::shared_ptr<link::Connection>& connection);
    void on_disconnected();
    void send_state(); // under m_mutex
    void arm_watch();
    void check_watchdog();

    boost::asio::any_io_executor m_executor;
    LaunchInfo m_info;
    std::shared_ptr<link::Reconnector> m_reconnector;
    boost::asio::steady_timer m_watch_timer;
    std::shared_ptr<Watchdog> m_watchdog;
    std::shared_ptr<LogOrders> m_log_orders;
    std::chrono::milliseconds m_watch_period{1'000};
    StopHandler m_on_stop;
    ConnectionHandler m_on_connection;

    mutable std::mutex m_mutex; // the state, and what is sent of it
    link::ProcessState m_state = link::ProcessState::loading;
    link::NotReadyCause m_cause = link::NotReadyCause::none;
    std::string m_detail;
    bool m_reported = false; // that state was handed to a connection
    std::condition_variable m_report;
    std::atomic<bool> m_stuck{false};
    std::atomic<bool> m_stop_called{false};
    std::atomic<bool> m_closing{false};
};

} // namespace cm::supervise
