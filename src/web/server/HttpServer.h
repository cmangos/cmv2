// SPDX-License-Identifier: MIT
// HTTP and WebSocket for the page, on one thread: it reads, bounds and times what comes, and gives each request to a function that
// answers. It knows nothing of accounts nor of services.
//
// Bounded: the connections (in all, and of one address; when all are taken, room_for() of Access.h), what one may send (8 KiB of headers, 4 KiB of body), how long it may take
// to send it. A WebSocket ("page") is only sent to: whatever it sends closes it. One that reads too slowly misses messages: it
// holds the one being sent and the latest one, nothing more.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/log/Log.h>

#include <boost/asio/awaitable.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/address.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/steady_timer.hpp>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cm::web
{

struct HttpRequest
{
    std::string method; // "GET"
    std::string path;   // "/api/session", without what follows '?'
    std::string body;
    std::vector<std::pair<std::string, std::string>> headers; // their names in lower case
    boost::asio::ip::address peer;
    boost::asio::ip::address own; // the address of ours it came to

    [[nodiscard]] std::string_view header(std::string_view lower_name) const noexcept; // the first one; empty: none
    [[nodiscard]] std::size_t count(std::string_view lower_name) const noexcept;
};

struct HttpReply
{
    unsigned status = 200;
    std::string_view type = "application/json";
    std::string body;
    std::shared_ptr<std::string const> shared; // instead of `body`: a file, not copied
    std::vector<std::pair<std::string, std::string>> headers;
};

struct HttpLimits
{
    std::size_t connections = 128;
    std::size_t per_address = 32;
    std::uint32_t header_bytes = 8192;
    std::uint64_t body_bytes = 4096;
    std::chrono::milliseconds request{10'000}; // to send a whole one, the wait before it included
    std::chrono::milliseconds reply{30'000};   // to take the answer
    std::chrono::milliseconds silence{30'000}; // of a WebSocket: asked whether it is still there at half of it
    std::chrono::milliseconds goodbye{500};    // at the end, to tell the pages
};

class HttpServer
{
public:
    // Which page a WebSocket belongs to: given back to close_pages().
    using Owner = std::array<std::uint8_t, 32>;
    struct Handlers
    {
        std::function<boost::asio::awaitable<HttpReply>(HttpRequest)> answer;
        // A WebSocket: whose it is, or why not.
        std::function<cm::expected<Owner, HttpReply>(HttpRequest const&)> admit;
        // One came or left.
        std::function<void(std::size_t pages)> on_pages;
        // Whether many may come through this address: it has no limit of its own.
        std::function<bool(boost::asio::ip::address const&)> is_proxy{}; // NOLINT(readability-redundant-member-init): or GCC and Clang want it given
    };

    HttpServer(boost::asio::io_context& io, cm::log::Log& log, Handlers handlers, HttpLimits limits = {});
    HttpServer(HttpServer const&) = delete;
    HttpServer& operator=(HttpServer const&) = delete;
    ~HttpServer();

    // Listens there from now on, and nowhere else; who is connected stays. An error: it listens nowhere.
    [[nodiscard]] cm::expected<boost::asio::ip::tcp::endpoint, std::string> listen(std::string const& address, std::uint16_t port);
    // To every page; the same to one that comes later, until the next one.
    void send(std::string message);
    // Those whose owner this refuses are closed, with the code 4001.
    void keep_pages(std::function<bool(Owner const&)> const& stays);
    void stop();

    [[nodiscard]] std::size_t pages() const noexcept;
    [[nodiscard]] std::size_t connections() const noexcept { return m_connections.size(); }

private:
    class Connection;
    class Page;
    void accept();
    void left(Connection const* connection);

    boost::asio::io_context& m_io;
    cm::log::Log& m_log;
    Handlers m_handlers;
    HttpLimits m_limits;
    boost::asio::ip::tcp::acceptor m_acceptor;
    boost::asio::steady_timer m_accept_retry;
    boost::asio::steady_timer m_goodbye;
    std::map<Connection const*, std::shared_ptr<Connection>> m_connections;
    std::shared_ptr<std::string const> m_last_sent;
    std::uint64_t m_next_number = 0;
    bool m_stopped = false;
};

} // namespace cm::web
