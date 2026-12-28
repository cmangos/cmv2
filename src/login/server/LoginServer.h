// SPDX-License-Identifier: MIT
// The login server's network side (Asio): accepts connections on the login port, admits them (server/Admission.h:
// per-address limits, a bounded number of logins in progress, a short wait for a place) and gives each admitted one a
// LoginSession, moving bytes and running its idle timer. Everything else is in the session.
//
// One thread (the io_context's). No exception on the network path: every Asio call takes an error_code. Login
// events go to the handler after the answer has been handed to the socket, never before.
#pragma once

#include "login/protocol/LoginSession.h"
#include "login/server/Admission.h"

#include <cm/bytes/Expected.h>
#include <cm/log/Log.h>

#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/steady_timer.hpp>

#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace cm::login
{

struct ServerCounters
{
    std::uint64_t connections = 0; // accepted by the socket, admitted or not
    std::uint64_t logins = 0;
    std::uint64_t reconnects = 0;
    std::uint64_t wrong_passwords = 0;
    std::uint64_t refused = 0; // every other failure of a served connection, timeouts included
};

// The admission's state now (its counters: AdmissionCounters).
struct AdmissionState
{
    std::size_t pending = 0;   // served, not authenticated yet
    std::size_t waiting = 0;   // waiting for a place
    std::size_t refusing = 0;  // refused, their answer on the way
    std::size_t addresses = 0; // addresses remembered by the per-address limits
};

class LoginServer
{
public:
    using EventHandler = std::function<void(LoginEvent const&)>;

    // The services and the admission's settings must outlive the server (both may change between two handlers of
    // its thread: they are read at each use).
    LoginServer(boost::asio::io_context& io, LoginServices services, AdmissionSettings const& admission,
        EventHandler on_event, cm::log::Log& log);
    LoginServer(LoginServer const&) = delete;
    LoginServer& operator=(LoginServer const&) = delete;
    ~LoginServer();

    // Starts listening; returns the local endpoint (its port, when 0 was asked).
    [[nodiscard]] cm::expected<boost::asio::ip::tcp::endpoint, std::string> listen(
        std::string_view address, std::uint16_t port);

    // Stops accepting and closes every connection. io_context::run() then returns once their handlers are done.
    void stop();

    [[nodiscard]] ServerCounters const& counters() const noexcept { return m_counters; }
    [[nodiscard]] AdmissionCounters const& admission_counters() const noexcept { return m_admission; }
    [[nodiscard]] AdmissionState admission_state() const noexcept;
    [[nodiscard]] std::size_t open_connections() const noexcept;

private:
    class Connection;
    using Clock = std::chrono::steady_clock;

    enum class Refusal : std::uint8_t
    {
        busy,
        address,
        rate,
    };

    void accept_next();
    void on_accept(boost::system::error_code const& ec, boost::asio::ip::tcp::socket socket);
    void dispatch(std::vector<LoginEvent> events);

    // The admission: a place given, a place freed (the next waiting one served), the waiting ones' deadline.
    void serve(std::shared_ptr<Connection> const& connection);
    void refuse(std::shared_ptr<Connection> const& connection, Refusal why);
    void release_place();
    void serve_waiting();
    void arm_wait_timer();
    void expire_waiting();
    void report_refusals(Clock::time_point now);

    boost::asio::io_context& m_io;
    boost::asio::ip::tcp::acceptor m_acceptor;
    boost::asio::steady_timer m_accept_retry;
    boost::asio::steady_timer m_wait_timer;
    LoginServices m_services;
    AdmissionSettings const& m_settings;
    EventHandler m_on_event;
    cm::log::Log& m_log;
    std::vector<std::weak_ptr<Connection>> m_connections;
    std::size_t m_prune_connections_at = 64; // m_connections' size at which its closed ones are dropped
    std::deque<std::shared_ptr<Connection>> m_waiting; // oldest first
    AddressLimits m_addresses;
    Clock::time_point m_addresses_pruned{};
    std::size_t m_pending = 0;
    std::size_t m_refusing = 0;
    bool m_wait_armed = false;
    ServerCounters m_counters;
    AdmissionCounters m_admission;
    // The refusals already in the log's warning (one line every report_every at most, under a flood).
    AdmissionCounters m_reported;
    Clock::time_point m_reported_at{};
    bool m_stopped = false;
};

// The client's address as text, IPv4-mapped IPv6 addresses shown as IPv4 (bans and IP locks compare text).
[[nodiscard]] std::string address_text(boost::asio::ip::address const& address);

// The name of a failure, for the logs.
[[nodiscard]] std::string_view to_string(FailReason reason) noexcept;

} // namespace cm::login
