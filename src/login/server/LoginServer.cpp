// SPDX-License-Identifier: MIT
#include "login/server/LoginServer.h"

#include <cm/log/Log.h>

#include <boost/asio/ip/v6_only.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/write.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <deque>
#include <format>
#include <span>
#include <utility>
#include <variant>

namespace cm::login
{

namespace asio = boost::asio;
using asio::ip::tcp;
using boost::system::error_code;

namespace
{

// A refused connection waits this long for its first request, to answer it "busy" (a real client sends it at once).
constexpr std::chrono::seconds refusal_linger{2};
// A refused password or code is answered this much later. The 3.3.5a client that gets its answer within a millisecond of its
// proof (a server on the same machine) sometimes misses it, and shows "Handshaking" until the connection closes. Guessing
// passwords is slower too.
constexpr std::chrono::milliseconds refused_proof_delay{100};
// Under a flood: one warning line about the refusals this often at most (each one is in the debug log).
constexpr std::chrono::seconds report_every{10};
// The per-address limits forget the addresses with nothing to remember this often.
constexpr std::chrono::seconds prune_every{10};

} // namespace

// One client connection: the socket, the idle timer and the login state machine. Admitted, it waits for a place (not
// read yet), is served (the state machine runs) or is refused (its first request answered "busy", then closed).
class LoginServer::Connection : public std::enable_shared_from_this<Connection>
{
public:
    enum class Mode : std::uint8_t
    {
        waiting,
        serving,
        refusing,
    };

    Connection(LoginServer& server, tcp::socket socket, Address address, std::string ip)
        : m_server(server), m_socket(std::move(socket)), m_timer(m_socket.get_executor()),
          m_hold_timer(m_socket.get_executor()),
          m_address(std::move(address)), m_ip(std::move(ip)), m_session(server.m_services, m_ip)
    {
    }

    [[nodiscard]] Address const& address() const noexcept { return m_address; }
    [[nodiscard]] std::string const& ip() const noexcept { return m_ip; }
    [[nodiscard]] bool closed() const noexcept { return m_closed; }
    [[nodiscard]] Clock::time_point deadline() const noexcept { return m_deadline; }

    // Counted open by the per-address limits: they are told when it closes.
    void counted() noexcept { m_counted = true; }
    // Waits for a place until `deadline` (nothing read meanwhile: its first request waits in the socket).
    void wait(Clock::time_point deadline) noexcept { m_deadline = deadline; }

    // A place among the logins in progress (counted by the server): the state machine starts.
    void serve()
    {
        m_mode = Mode::serving;
        m_holds_place = true;
        process(m_session.start());
        if (!m_closing && !m_closed)
            read();
    }

    // Refused: its first request is answered "busy" if it comes within refusal_linger (`answer`), then it is closed.
    void refuse(bool answer)
    {
        m_mode = Mode::refusing;
        if (!answer)
        {
            close();
            return;
        }
        auto const generation = ++m_timer_generation;
        m_timer.expires_after(refusal_linger);
        m_timer.async_wait([self = shared_from_this(), generation](error_code const& ec) {
            if (!ec && generation == self->m_timer_generation)
                self->close();
        });
        read();
    }

    // Closes now, dropping what was not written; gives back its place and its address's count.
    void close()
    {
        if (m_closed)
            return;
        m_closed = true;
        m_timer.cancel();
        m_hold_timer.cancel();
        error_code ec;
        (void)m_socket.shutdown(tcp::socket::shutdown_both, ec);
        (void)m_socket.close(ec);
        m_server.m_log.debug("connection {}: closed", m_ip);
        if (m_counted)
            m_server.m_addresses.leave(m_address);
        if (m_mode == Mode::refusing)
            --m_server.m_refusing;
        give_back_place();
    }

private:
    void read()
    {
        m_reading = true;
        m_socket.async_read_some(asio::buffer(m_buffer), [self = shared_from_this()](error_code const& ec, std::size_t size) {
            self->m_reading = false;
            self->on_read(ec, size);
        });
    }

    void on_read(error_code const& ec, std::size_t size)
    {
        if (m_closed || m_closing)
            return;
        if (ec)
        {
            // The client left (or the connection broke): nothing to answer.
            close();
            return;
        }
        if (m_mode == Mode::refusing)
        {
            answer_busy(std::span<const std::uint8_t>{m_buffer.data(), size});
            return;
        }
        process(m_session.receive(std::span<const std::uint8_t>{m_buffer.data(), size}));
        read_on();
    }

    // The next requests, once the answers to the last ones are gone: a client that asks without reading would fill the memory. What
    // it sends then waits in its own socket, and the time limit of the session goes on.
    void read_on()
    {
        if (!m_reading && !m_closing && !m_closed && m_pending.empty())
            read();
    }

    // The answer a client understands at its first request: "try again later". A reconnect has no such
    // answer: the clients wait for a whole challenge before they read a result, so the connection is just closed.
    void answer_busy(std::span<const std::uint8_t> data)
    {
        if (!data.empty() && data.front() == static_cast<std::uint8_t>(Command::logon_challenge))
            m_pending.push_back(encode_challenge_failure(AuthResult::db_busy));
        m_closing = true;
        if (!m_writing)
            write_next();
    }

    void process(Output out)
    {
        if (!out.send.empty())
        {
            if (m_session.state() == LoginState::refused && out.send.front() == static_cast<std::uint8_t>(Command::logon_proof))
                hold();
            m_pending.push_back(std::move(out.send));
        }
        if (out.close)
        {
            m_closing = true;
            m_timer.cancel();
        }
        else if (out.timer)
        {
            arm(*out.timer);
        }
        // Authenticated, or refused (its answer on the way, until the client closes): no longer a login in progress,
        // its place goes to the next one waiting. It still counts for its address until it is closed.
        if (m_session.state() == LoginState::authenticated || m_session.state() == LoginState::refused)
            give_back_place();
        if (!m_writing)
            write_next();
        // After the answer was handed to the socket: what the login changes is applied off its path.
        if (!out.events.empty())
            m_server.dispatch(std::move(out.events));
    }

    // What is written from now on waits a little.
    void hold()
    {
        m_held = true;
        m_hold_timer.expires_after(refused_proof_delay);
        m_hold_timer.async_wait([self = shared_from_this()](error_code const&) {
            self->m_held = false;
            if (!self->m_writing)
                self->write_next();
        });
    }

    void give_back_place()
    {
        if (!m_holds_place)
            return;
        m_holds_place = false;
        m_server.release_place();
    }

    // Not recursive: on_write runs later, from the io_context.
    void write_next() // NOLINT(misc-no-recursion)
    {
        if (m_closed || m_held)
            return;
        if (m_pending.empty())
        {
            if (m_closing)
                close();
            return;
        }
        m_writing = true;
        asio::async_write(m_socket, asio::buffer(m_pending.front()),
            [self = shared_from_this()](error_code const& ec, std::size_t) { self->on_write(ec); }); // NOLINT(misc-no-recursion)
    }

    void on_write(error_code const& ec) // NOLINT(misc-no-recursion): see write_next
    {
        m_writing = false;
        if (m_closed)
            return;
        if (ec)
        {
            close();
            return;
        }
        m_pending.pop_front();
        write_next();
        read_on();
    }

    void arm(std::chrono::milliseconds duration)
    {
        // A wait cancelled by expires_after() may already be queued with success: the generation tells it apart.
        auto const generation = ++m_timer_generation;
        m_timer.expires_after(duration);
        m_timer.async_wait([self = shared_from_this(), generation](error_code const& ec) {
            self->on_timer(ec, generation);
        });
    }

    void on_timer(error_code const& ec, std::uint64_t generation)
    {
        if (ec || generation != m_timer_generation || m_closed || m_closing)
            return;
        // Before its authentication, a connection that does not move on is slow or silent: what the limits fight. A
        // refused one whose client did not close is neither.
        if (m_session.state() == LoginState::authenticated)
            ++m_server.m_admission.closed_idle;
        else if (m_session.state() != LoginState::refused)
            ++m_server.m_admission.closed_slow;
        process(m_session.timeout());
    }

    LoginServer& m_server;
    tcp::socket m_socket;
    asio::steady_timer m_timer;
    asio::steady_timer m_hold_timer;
    Address m_address;
    std::string m_ip;
    LoginSession m_session;
    std::array<std::uint8_t, 2048> m_buffer{};
    std::deque<std::vector<std::uint8_t>> m_pending;
    std::uint64_t m_timer_generation = 0;
    Clock::time_point m_deadline{};
    Mode m_mode = Mode::waiting;
    bool m_counted = false;     // by the per-address limits
    bool m_holds_place = false; // among the logins in progress
    bool m_reading = false;
    bool m_writing = false;
    bool m_held = false;    // nothing written until m_hold_timer
    bool m_closing = false; // close once everything is written
    bool m_closed = false;
};

LoginServer::LoginServer(asio::io_context& io, LoginServices services, AdmissionSettings const& admission,
    EventHandler on_event, cm::log::Log& log)
    : m_io(io), m_acceptor(io), m_accept_retry(io), m_wait_timer(io), m_services(services), m_settings(admission),
      m_on_event(std::move(on_event)), m_log(log)
{
}

LoginServer::~LoginServer()
{
    try
    {
        stop();
    }
    catch (...) // NOLINT(bugprone-empty-catch): a timer that cannot be cancelled; the process is ending anyway
    {
    }
}

cm::expected<tcp::endpoint, std::string> LoginServer::listen(std::string_view address, std::uint16_t port)
{
    error_code ec;
    auto const ip = asio::ip::make_address(std::string{address}, ec);
    if (ec)
        return cm::unexpected(std::format("'{}' is not an IP address", address));
    tcp::endpoint const endpoint{ip, port};
    auto const failed = [&](std::string_view step) {
        auto why = std::format("cannot {} {}:{}: {}", step, address, port, ec.message());
        error_code ignored;
        (void)m_acceptor.close(ignored); // it may be tried again
        return cm::unexpected(std::move(why));
    };

    (void)m_acceptor.open(endpoint.protocol(), ec);
    if (ec)
        return failed("open");
#ifndef _WIN32 // there, it would let another program take the port as well
    (void)m_acceptor.set_option(tcp::acceptor::reuse_address(true), ec);
    if (ec)
        return failed("configure");
#endif
    if (ip.is_v6() && ip.to_v6().is_unspecified())
    {
        // "::" takes IPv4 clients too.
        (void)m_acceptor.set_option(asio::ip::v6_only(false), ec);
        if (ec)
            return failed("configure");
    }
    (void)m_acceptor.bind(endpoint, ec);
    if (ec)
        return failed("bind");
    (void)m_acceptor.listen(asio::socket_base::max_listen_connections, ec);
    if (ec)
        return failed("listen on");
    auto local = m_acceptor.local_endpoint(ec);
    if (ec)
        return failed("read the address of");
    m_stopped = false;
    accept_next();
    return local;
}

void LoginServer::accept_next()
{
    m_acceptor.async_accept(
        [this](error_code const& ec, tcp::socket socket) { on_accept(ec, std::move(socket)); });
}

void LoginServer::on_accept(error_code const& ec, tcp::socket socket)
{
    if (m_stopped || ec == asio::error::operation_aborted)
        return;
    if (ec)
    {
        // Out of descriptors, or similar: wait a little rather than spin on the error.
        m_log.warning("accept failed: {}", ec.message());
        m_accept_retry.expires_after(std::chrono::milliseconds{100});
        m_accept_retry.async_wait([this](error_code const& wait_ec) {
            if (!wait_ec && !m_stopped)
                accept_next();
        });
        return;
    }
    accept_next();

    error_code peer_ec;
    auto const peer = socket.remote_endpoint(peer_ec);
    if (peer_ec)
        return; // already gone
    error_code option_ec;
    (void)socket.set_option(tcp::no_delay(true), option_ec); // small packets, answered at once

    ++m_counters.connections;
    if (m_connections.size() >= m_prune_connections_at)
    {
        // Amortized: a burst of thousands of connections must not scan them all at each one.
        std::erase_if(m_connections, [](auto const& connection) { return connection.expired(); });
        m_prune_connections_at = std::max<std::size_t>(64, 2 * m_connections.size());
    }
    auto connection =
        std::make_shared<Connection>(*this, std::move(socket), address_of(peer.address()), address_text(peer.address()));
    m_log.debug("connection {}: accepted", connection->ip());
    m_connections.push_back(connection);

    auto const now = Clock::now();
    if (now - m_addresses_pruned >= prune_every)
    {
        m_addresses.prune(now, m_settings);
        m_addresses_pruned = now;
    }
    switch (m_addresses.arrive(connection->address(), now, m_settings))
    {
    case AddressLimits::Verdict::too_many:
        refuse(connection, Refusal::address);
        return;
    case AddressLimits::Verdict::too_fast:
        refuse(connection, Refusal::rate);
        return;
    case AddressLimits::Verdict::pass:
        connection->counted();
        break;
    case AddressLimits::Verdict::exempt:
        break;
    }

    serve_waiting(); // places given back by a larger max_pending first
    if (m_waiting.empty() && m_pending < m_settings.max_pending)
    {
        serve(connection);
        return;
    }
    if (m_settings.queue_wait.count() <= 0 || m_waiting.size() >= waiting_per_pending * m_settings.max_pending)
    {
        refuse(connection, Refusal::busy);
        return;
    }
    connection->wait(now + m_settings.queue_wait);
    m_waiting.push_back(std::move(connection));
    m_admission.peak_waiting = std::max<std::uint64_t>(m_admission.peak_waiting, m_waiting.size());
    arm_wait_timer();
}

void LoginServer::serve(std::shared_ptr<Connection> const& connection)
{
    ++m_pending;
    ++m_admission.served;
    m_admission.peak_pending = std::max<std::uint64_t>(m_admission.peak_pending, m_pending);
    connection->serve();
}

void LoginServer::refuse(std::shared_ptr<Connection> const& connection, Refusal why)
{
    std::string_view reason;
    switch (why)
    {
    case Refusal::busy:
        ++m_admission.refused_busy;
        reason = "busy";
        break;
    case Refusal::address:
        ++m_admission.refused_address;
        reason = "too many connections from its address";
        break;
    case Refusal::rate:
        ++m_admission.refused_rate;
        reason = "too many new connections from its address";
        break;
    }
    m_log.debug("connection {}: refused ({})", connection->ip(), reason);
    report_refusals(Clock::now());
    // An answer holds a socket for refusal_linger at most (a real client sends its request at once): as many at once
    // as may wait for a place, the others are closed without one.
    ++m_refusing;
    connection->refuse(m_refusing <= waiting_per_pending * m_settings.max_pending);
}

void LoginServer::release_place()
{
    if (m_pending > 0)
        --m_pending;
    serve_waiting();
}

void LoginServer::serve_waiting()
{
    while (!m_stopped && !m_waiting.empty() && m_pending < m_settings.max_pending)
    {
        auto connection = std::move(m_waiting.front());
        m_waiting.pop_front();
        if (connection->closed())
            continue;
        ++m_admission.waited;
        serve(connection);
    }
}

void LoginServer::arm_wait_timer()
{
    if (m_waiting.empty() || m_wait_armed || m_stopped)
        return;
    m_wait_armed = true;
    m_wait_timer.expires_at(m_waiting.front()->deadline());
    m_wait_timer.async_wait([this](error_code const& ec) {
        m_wait_armed = false;
        if (!ec && !m_stopped)
            expire_waiting();
    });
}

void LoginServer::expire_waiting()
{
    // Oldest first, so the deadlines are in order (unless queue_wait changed meanwhile: then one waits a little more).
    auto const now = Clock::now();
    while (!m_waiting.empty() && m_waiting.front()->deadline() <= now)
    {
        auto connection = std::move(m_waiting.front());
        m_waiting.pop_front();
        if (!connection->closed())
            refuse(connection, Refusal::busy);
    }
    arm_wait_timer();
}

void LoginServer::report_refusals(Clock::time_point now)
{
    if (m_reported_at != Clock::time_point{} && now - m_reported_at < report_every)
        return;
    auto const busy = m_admission.refused_busy - m_reported.refused_busy;
    auto const address = m_admission.refused_address - m_reported.refused_address;
    auto const rate = m_admission.refused_rate - m_reported.refused_rate;
    auto const since = m_reported_at == Clock::time_point{}
                           ? std::string{}
                           : std::format(" in {} s", std::chrono::duration_cast<std::chrono::seconds>(now - m_reported_at).count());
    auto const total = busy + address + rate;
    m_log.warning("login port: {} connection{} refused{} (busy {}, too many from one address {}, too fast from one "
                  "address {}); {} logins in progress, {} waiting (status: login.admission)",
        total, total == 1 ? "" : "s", since, busy, address, rate, m_pending, m_waiting.size());
    m_reported = m_admission;
    m_reported_at = now;
}

void LoginServer::dispatch(std::vector<LoginEvent> events)
{
    for (auto const& event : events)
    {
        if (auto const* success = std::get_if<LoginSucceeded>(&event))
            ++(success->reconnect ? m_counters.reconnects : m_counters.logins);
        else if (std::holds_alternative<WrongPassword>(event))
            ++m_counters.wrong_passwords;
        else if (auto const* failed = std::get_if<LoginFailed>(&event);
                 failed != nullptr && failed->reason != FailReason::wrong_password && failed->reason != FailReason::wrong_second_factor)
            ++m_counters.refused;
    }
    if (!m_on_event)
        return;
    asio::post(m_io, [this, events = std::move(events)] {
        for (auto const& event : events)
            m_on_event(event);
    });
}

void LoginServer::stop()
{
    m_stopped = true;
    error_code ec;
    (void)m_acceptor.close(ec);
    m_accept_retry.cancel();
    m_wait_timer.cancel();
    for (auto const& weak : m_connections)
    {
        if (auto connection = weak.lock())
            connection->close();
    }
    m_connections.clear();
    m_waiting.clear();
}

std::size_t LoginServer::open_connections() const noexcept
{
    return static_cast<std::size_t>(
        std::ranges::count_if(m_connections, [](auto const& connection) { return !connection.expired(); }));
}

AdmissionState LoginServer::admission_state() const noexcept
{
    return AdmissionState{
        .pending = m_pending, .waiting = m_waiting.size(), .refusing = m_refusing, .addresses = m_addresses.tracked()};
}

std::string address_text(asio::ip::address const& address)
{
    if (address.is_v6() && address.to_v6().is_v4_mapped())
        return asio::ip::make_address_v4(asio::ip::v4_mapped, address.to_v6()).to_string();
    return address.to_string();
}

std::string_view to_string(FailReason reason) noexcept
{
    switch (reason)
    {
    case FailReason::malformed:
        return "malformed packet";
    case FailReason::unexpected_command:
        return "unexpected command";
    case FailReason::timeout:
        return "timeout";
    case FailReason::ip_banned:
        return "IP banned";
    case FailReason::unknown_account:
        return "unknown account";
    case FailReason::ip_locked:
        return "locked to another IP";
    case FailReason::broken_credentials:
        return "unusable credentials";
    case FailReason::banned:
        return "account banned";
    case FailReason::suspended:
        return "account suspended";
    case FailReason::unsupported_build:
        return "build not accepted";
    case FailReason::client_not_allowed:
        return "the account is limited to other clients";
    case FailReason::wrong_password:
        return "wrong password";
    case FailReason::missing_second_factor:
        return "second factor missing";
    case FailReason::wrong_second_factor:
        return "wrong second factor";
    case FailReason::used_second_factor:
        return "second factor used already";
    case FailReason::version_mismatch:
        return "client version mismatch";
    case FailReason::no_session:
        return "reconnect without session";
    case FailReason::wrong_session_proof:
        return "wrong reconnect proof";
    case FailReason::store_failure:
        return "database unavailable";
    case FailReason::internal_error:
        return "internal error";
    }
    return "unknown";
}

} // namespace cm::login
