// SPDX-License-Identifier: MIT
// The local API's transport: a Unix domain socket in the data directory (`<data>/login.sock`, Services.h; Windows has them
// too), one
// JSON request per line (Envelope.h), answered in order by the service's dispatcher (a command answered later,
// Dispatcher::add_async, holds the next requests of its connection until it is). A connection's subscriptions (op sub,
// Dispatcher::add_subscription) send their events between the replies; they end with unsub, or with the connection.
// What waits to be written is bounded: past 1 MiB an event is not sent (the subscription is told), and the next
// request is not read until the queue is short again (it is read as soon as it is: an unsub under a steady flow of
// events too); the server never waits for a client. A client whose queue stays full for the stall limit (30 s) is
// disconnected, which ends its subscriptions: a console paused for days holds nothing.
//
// Only the service's own user gets in: the socket file is private (cm/paths/Private.h) before anybody can connect, and each
// connection's peer is checked (its user must be ours) where the system tells it. A socket file left by a server
// that died is replaced; one that still answers means another instance of the service runs on this data directory:
// refused.
//
//     cm::admin::Dispatcher dispatcher{"the login service", table};
//     cm::admin::ApiServer api{io, dispatcher, log};
//     if (auto const listening = api.listen(cm::admin::socket_path(data_dir, cm::admin::Service::login)); !listening)
//         ...
//
// One thread (the io_context's), no exception on the network path, bounded requests and connections.
#pragma once

#include <cm/admin/Dispatcher.h>
#include <cm/admin/Socket.h>
#include <cm/log/Log.h>

#include <cm/bytes/Expected.h>

#include <boost/asio/io_context.hpp>
#include <boost/asio/local/stream_protocol.hpp>
#include <boost/asio/steady_timer.hpp>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace cm::admin
{

class ApiServer
{
public:
    static constexpr std::size_t max_connections = 32;

    // The dispatcher and the log must outlive the server. Messages name the dispatcher's service.
    ApiServer(boost::asio::io_context& io, Dispatcher const& dispatcher, log::Log& log);
    ApiServer(ApiServer const&) = delete;
    ApiServer& operator=(ApiServer const&) = delete;
    ~ApiServer(); // stop()

    // Creates the socket file and listens on it.
    [[nodiscard]] cm::expected<void, std::string> listen(std::filesystem::path const& path);

    // Stops accepting, closes every connection, removes the socket file.
    void stop();

    [[nodiscard]] std::size_t open_connections() const noexcept;
    // How long a client's queue may stay full before it is disconnected (30 s; the tests shorten it).
    void set_stall_limit(std::chrono::milliseconds limit) noexcept { m_stall_limit = limit; }
    [[nodiscard]] std::uint64_t requests() const noexcept { return m_requests; }

private:
    class Connection;

    void accept_next();
    void on_accept(boost::system::error_code const& ec, boost::asio::local::stream_protocol::socket socket);

    boost::asio::local::stream_protocol::acceptor m_acceptor;
    boost::asio::steady_timer m_accept_retry;
    Dispatcher const& m_dispatcher;
    log::Log& m_log;
    std::filesystem::path m_path;
    std::vector<std::weak_ptr<Connection>> m_connections;
    std::uint64_t m_requests = 0;
    std::chrono::milliseconds m_stall_limit{30'000};
    bool m_stopped = false;
};

} // namespace cm::admin
