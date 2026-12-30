// SPDX-License-Identifier: MIT
#include "web/server/HttpServer.h"

#include "web/server/Access.h"

#include <boost/asio/co_spawn.hpp>
#include <boost/asio/detached.hpp>
#include <boost/asio/ip/v6_only.hpp>
#include <boost/asio/redirect_error.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <boost/beast/core/flat_buffer.hpp>
#include <boost/beast/core/tcp_stream.hpp>
#include <boost/beast/http.hpp>
#include <boost/beast/websocket.hpp>

#include <cm/link/Text.h>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <exception>
#include <format>
#include <functional>
#include <optional>
#include <ranges>

namespace cm::web
{

namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
namespace websocket = beast::websocket;
using asio::ip::tcp;
using boost::system::error_code;

namespace
{

constexpr std::uint16_t session_over = 4001; // of ours: the page asks who it is again

// Nothing comes from elsewhere, nothing runs that is not in our files, nobody shows us inside their page.
constexpr std::array<std::pair<std::string_view, std::string_view>, 7> on_every_reply{{
    {"Content-Security-Policy", "default-src 'none'; script-src 'self'; style-src 'self'; img-src 'self'; font-src 'self'; connect-src 'self'; "
                                "manifest-src 'self'; base-uri 'none'; form-action 'none'; frame-ancestors 'none'"},
    {"X-Content-Type-Options", "nosniff"},
    {"X-Frame-Options", "DENY"},
    {"Referrer-Policy", "no-referrer"},
    {"Cross-Origin-Opener-Policy", "same-origin"},
    {"Cross-Origin-Resource-Policy", "same-origin"},
    {"Permissions-Policy", "camera=(), geolocation=(), microphone=()"},
}};

template <class Message>
void dress(Message& message)
{
    for (auto const& [name, value] : on_every_reply)
        message.set(name, value);
    if (message.find(http::field::cache_control) == message.end())
        message.set(http::field::cache_control, "no-store");
}

HttpRequest plain(http::request<http::string_body>& from, asio::ip::address peer, asio::ip::address own)
{
    HttpRequest out;
    out.method = from.method_string();
    std::string_view const target{from.target()};
    out.path = target.substr(0, target.find('?'));
    out.body = std::move(from.body());
    for (auto const& field : from)
    {
        std::string name{field.name_string()};
        for (auto& c : name)
            if (c >= 'A' && c <= 'Z')
                c = static_cast<char>(c - 'A' + 'a');
        out.headers.emplace_back(std::move(name), std::string{field.value()});
    }
    out.peer = std::move(peer);
    out.own = std::move(own);
    return out;
}

} // namespace

std::string_view HttpRequest::header(std::string_view lower_name) const noexcept
{
    for (auto const& [name, value] : headers)
        if (name == lower_name)
            return value;
    return {};
}

std::size_t HttpRequest::count(std::string_view lower_name) const noexcept
{
    return static_cast<std::size_t>(std::ranges::count(headers | std::views::keys, lower_name));
}

namespace
{

using namespace std::chrono_literals;
constexpr auto slow = 3s; // for a page to be open, or told something

// "/ws?asked=1798619446105": when the page wanted it, by the clock of its browser. Nothing: it does not say, or its clock is not ours.
std::optional<std::chrono::milliseconds> kept_by_its_browser(std::string_view target)
{
    constexpr std::string_view name = "?asked=";
    auto const at = target.find(name);
    if (at == std::string_view::npos)
        return std::nullopt;
    auto const text = target.substr(at + name.size());
    std::int64_t asked = 0;
    if (auto const [end, error] = std::from_chars(text.data(), text.data() + text.size(), asked); error != std::errc{} || end != text.data() + text.size())
        return std::nullopt;
    auto const now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    constexpr std::int64_t longest = 3'600'000;
    if (asked > now || asked < now - longest)
        return std::nullopt;
    return std::chrono::milliseconds{now - asked};
}

} // namespace

// A WebSocket: only sent to.
class HttpServer::Page
{
public:
    Page(beast::tcp_stream stream, Owner const& owner) : m_socket(std::move(stream)), m_owner(owner) {}

    [[nodiscard]] Owner const& owner() const noexcept { return m_owner; }
    [[nodiscard]] websocket::stream<beast::tcp_stream>& socket() noexcept { return m_socket; }

    // `self` keeps the connection, and this with it.
    void send(std::shared_ptr<Connection> const& self, std::shared_ptr<std::string const> message)
    {
        if (m_closing)
            return;
        m_next = std::move(message); // the one that waited is out of date: forgotten
        if (!m_sending)
            write(self);
    }

    void close(std::shared_ptr<Connection> const& self, websocket::close_reason const& why)
    {
        if (std::exchange(m_closing, true))
            return;
        m_next.reset();
        m_socket.async_close(why, [self](error_code const&) {});
    }

    // Once the first message has gone out.
    void on_first_sent(std::function<void()> tell) { m_on_first_sent = std::move(tell); }

    void drop()
    {
        m_closing = true;
        beast::get_lowest_layer(m_socket).close();
    }

private:
    void write(std::shared_ptr<Connection> const& self)
    {
        m_sending = std::exchange(m_next, nullptr);
        m_socket.async_write(asio::buffer(*m_sending), [this, self](error_code const& error, std::size_t) {
            m_sending.reset();
            if (auto const tell = std::exchange(m_on_first_sent, nullptr); tell && !error)
                tell();
            if (!error && m_next && !m_closing)
                write(self);
        });
    }

    websocket::stream<beast::tcp_stream> m_socket;
    Owner m_owner;
    std::shared_ptr<std::string const> m_sending;
    std::shared_ptr<std::string const> m_next;
    std::function<void()> m_on_first_sent;
    bool m_closing = false;
};

class HttpServer::Connection : public std::enable_shared_from_this<HttpServer::Connection>
{
public:
    Connection(HttpServer& server, tcp::socket socket, asio::ip::address peer, asio::ip::address own)
        : m_server(&server), m_stream(std::move(socket)), m_peer(std::move(peer)), m_own(std::move(own)), m_number(server.m_next_number++)
    {
    }

    [[nodiscard]] Page* page() noexcept { return m_page ? &*m_page : nullptr; }

    void drop()
    {
        m_is_dropped = true;
        if (m_page)
            m_page->drop();
        else
            m_stream.close();
    }
    [[nodiscard]] bool is_dropped() const noexcept { return m_is_dropped; } // it ends a moment later
    [[nodiscard]] Held held() const { return {.peer = m_peer, .number = m_number, .may_go = !m_page && !m_works}; }

    void start()
    {
        asio::co_spawn(m_server->m_io, serve(), [self = shared_from_this()](std::exception_ptr const& thrown) {
            if (thrown)
                self->failed(thrown);
            self->drop();
            if (self->m_server != nullptr)
                self->m_server->left(self.get());
        });
    }
    void forget_server() noexcept { m_server = nullptr; }

private:
    void failed(std::exception_ptr const& thrown) const
    {
        if (m_server == nullptr)
            return;
        try
        {
            std::rethrow_exception(thrown);
        }
        catch (std::exception const& error)
        {
            m_server->m_log.error("the page: a connection failed: {}", error.what());
        }
    }

    // The requests of one connection, one after the other.
    asio::awaitable<void> serve()
    {
        beast::flat_buffer buffer;
        while (m_server != nullptr)
        {
            http::request_parser<http::string_body> parser;
            parser.header_limit(m_server->m_limits.header_bytes);
            parser.body_limit(m_server->m_limits.body_bytes);
            m_stream.expires_after(m_server->m_limits.request);
            error_code error;
            co_await http::async_read(m_stream, buffer, parser, asio::redirect_error(asio::use_awaitable, error));
            if (error == http::error::body_limit)
            {
                HttpReply too_long;
                too_long.status = 413;
                too_long.type = "text/plain";
                too_long.body = "too long\n";
                co_await write(too_long, 11, false, false);
            }
            if (error || m_server == nullptr)
                co_return; // gone, too slow, too long, or not HTTP
            auto message = parser.release();
            auto const version = message.version();
            bool const is_upgrade = websocket::is_upgrade(message);
            bool const keep = message.keep_alive();
            auto request = plain(message, m_peer, m_own);
            if (is_upgrade)
            {
                auto const owner = m_server->m_handlers.admit(request);
                if (owner)
                    co_return co_await serve_page(message, *owner);
                co_await write(owner.error(), version, false, false);
                co_return;
            }
            bool const is_head = request.method == "HEAD";
            m_stream.expires_never(); // the answer takes its own time
            m_answers = true;
            m_works = true;
            auto const reply = co_await m_server->m_handlers.answer(std::move(request));
            m_works = false;
            bool const is_last = !keep || m_server == nullptr || m_server->m_stopped;
            bool const written = co_await write(reply, version, !is_last, is_head);
            m_answers = false;
            if (!written || is_last || m_server == nullptr || m_server->m_stopped)
                co_return;
        }
    }

    asio::awaitable<bool> write(HttpReply const& reply, unsigned version, bool keep, bool without_body)
    {
        if (m_server == nullptr)
            co_return false;
        auto const& body = reply.shared ? *reply.shared : reply.body;
        http::response<http::buffer_body> head{static_cast<http::status>(reply.status), version};
        head.set(http::field::content_type, reply.type);
        for (auto const& [name, value] : reply.headers)
            head.set(name, value);
        dress(head);
        head.keep_alive(keep);
        head.content_length(body.size());
        head.body().data = nullptr;
        head.body().more = false;
        http::response_serializer<http::buffer_body> serializer{head};
        m_stream.expires_after(m_server->m_limits.reply);
        error_code error;
        co_await http::async_write_header(m_stream, serializer, asio::redirect_error(asio::use_awaitable, error));
        if (!error && !without_body && !body.empty())
            co_await asio::async_write(m_stream, asio::buffer(body), asio::redirect_error(asio::use_awaitable, error));
        co_return !error;
    }

    asio::awaitable<void> serve_page(http::request<http::string_body> const& request, Owner owner)
    {
        m_stream.expires_never(); // the WebSocket has its own limits
        m_page.emplace(std::move(m_stream), owner);
        auto& socket = m_page->socket();
        auto const& silence = m_server->m_limits.silence;
        socket.set_option(websocket::stream_base::timeout{m_server->m_limits.request, silence, true});
        auto const began = std::chrono::steady_clock::now();
        auto const since = [](std::chrono::steady_clock::time_point then) {
            return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - then);
        };
        // A browser may keep it to itself before it asks us: what it says of that is the only trace of it.
        auto const kept = kept_by_its_browser(request.target());
        auto const agent = link::printable_text(std::string_view{request[http::field::user_agent]}.substr(0, 200));
        socket.set_option(websocket::stream_base::decorator([](websocket::response_type& reply) { dress(reply); }));
        socket.read_message_max(256);
        error_code error;
        co_await socket.async_accept(request, asio::redirect_error(asio::use_awaitable, error));
        if (error || m_server == nullptr)
            co_return;
        m_is_open = true;
        m_server->m_log.print(kept.value_or(0ms) > slow ? log::Level::warning : log::Level::info, "the page: {} is open from {}{}, {}", m_number, m_peer.to_string(),
            kept ? std::format(", {} ms after it was wanted by the clock of its browser", kept->count()) : std::string{}, agent);
        m_page->on_first_sent([this, began, since] {
            if (auto const waited = since(began); m_server != nullptr)
                m_server->m_log.print(waited > slow ? log::Level::warning : log::Level::info, "the page: {} was sent the state of the server, {} ms after it asked", m_number, waited.count());
        });
        m_server->m_handlers.on_pages(m_server->pages());
        if (m_server != nullptr && m_server->m_last_sent)
            m_page->send(shared_from_this(), m_server->m_last_sent);
        // It has nothing to say: this waits for its end, and answers its control frames.
        beast::flat_buffer buffer;
        co_await socket.async_read(buffer, asio::redirect_error(asio::use_awaitable, error));
        if (!error)
        {
            m_page->close(shared_from_this(), {websocket::close_code::policy_error, "nothing is taken here"});
            while (!error) // until it is closed: what else comes is not kept
            {
                buffer.clear();
                co_await socket.async_read(buffer, asio::redirect_error(asio::use_awaitable, error));
            }
        }
        if (m_server != nullptr)
            m_server->m_log.info("the page: {} is closed after {} s: {} (code {})", m_number, since(began).count() / 1000, error.message(), static_cast<unsigned>(socket.reason().code));
    }

public:
    [[nodiscard]] bool is_open_page() const noexcept { return m_is_open; }
    [[nodiscard]] bool is_answering() const noexcept { return m_answers; }

private:
    HttpServer* m_server; // null once it is gone
    beast::tcp_stream m_stream;
    std::optional<Page> m_page; // then the stream is there
    asio::ip::address m_peer;
    asio::ip::address m_own;
    std::uint64_t m_number;
    bool m_is_open = false;
    bool m_is_dropped = false;
    bool m_works = false;   // its answer is being made
    bool m_answers = false; // a request was read, its reply is not written yet
};

HttpServer::HttpServer(asio::io_context& io, cm::log::Log& log, Handlers handlers, HttpLimits limits)
    : m_io(io), m_log(log), m_handlers(std::move(handlers)), m_limits(limits), m_acceptor(io), m_accept_retry(io), m_goodbye(io)
{
}

HttpServer::~HttpServer()
{
    for (auto const& [key, connection] : m_connections)
    {
        connection->forget_server();
        connection->drop();
    }
}

cm::expected<tcp::endpoint, std::string> HttpServer::listen(std::string const& address, std::uint16_t port)
{
    error_code error;
    m_accept_retry.cancel();
    (void)m_acceptor.close(error);
    if (m_stopped)
        return cm::unexpected(std::string{"it stops"});
    auto const ip = asio::ip::make_address(address, error);
    if (error)
        return cm::unexpected(std::format("'{}' is not an address", address));
    tcp::endpoint const where{ip, port};
    (void)m_acceptor.open(where.protocol(), error);
#ifndef _WIN32 // there, it would share a port in use
    if (!error)
        (void)m_acceptor.set_option(asio::socket_base::reuse_address{true}, error);
#endif
    if (!error && ip.is_v6() && ip.is_unspecified())
        (void)m_acceptor.set_option(asio::ip::v6_only{false}, error); // IPv4 too
    if (!error)
        (void)m_acceptor.bind(where, error);
    if (!error)
        (void)m_acceptor.listen(asio::socket_base::max_listen_connections, error);
    if (error)
    {
        auto why = std::format("{}:{}: {}", address, port, error.message());
        (void)m_acceptor.close(error);
        return cm::unexpected(std::move(why));
    }
    accept();
    return m_acceptor.local_endpoint(error);
}

void HttpServer::accept()
{
    m_acceptor.async_accept(m_io, [this](error_code const& error, tcp::socket socket) {
        if (error == asio::error::operation_aborted || m_stopped || !m_acceptor.is_open())
            return;
        if (error)
        {
            // Out of files, most often: a moment later.
            m_accept_retry.expires_after(std::chrono::seconds{1});
            m_accept_retry.async_wait([this](error_code const& cancelled) {
                if (!cancelled)
                    accept();
            });
            return;
        }
        error_code gone;
        auto const peer = socket.remote_endpoint(gone).address();
        auto const own = gone ? asio::ip::address{} : socket.local_endpoint(gone).address();
        std::vector<Held> held;
        held.reserve(m_connections.size());
        for (auto const& [key, one] : m_connections)
            if (!one->is_dropped())
                held.push_back(one->held());
        auto const room = room_for(peer, held, m_limits.connections,
            m_handlers.is_proxy && m_handlers.is_proxy(peer) ? m_limits.connections : m_limits.per_address);
        if (!gone && !room.is_refused)
        {
            if (room.leaves)
                std::ranges::find_if(m_connections, [&](auto const& one) { return one.second->held().number == *room.leaves; })->second->drop();
            // A reply is written in two times, its head then its body: without this, the second one waits 40 ms for the first.
            (void)socket.set_option(tcp::no_delay{true}, gone);
            auto const connection = std::make_shared<Connection>(*this, std::move(socket), peer, own);
            m_connections.emplace(connection.get(), connection);
            connection->start();
        }
        else
            (void)socket.close(gone); // too many
        accept();
    });
}

void HttpServer::left(Connection const* connection)
{
    auto const found = m_connections.find(connection);
    if (found == m_connections.end())
        return;
    auto const kept = std::move(found->second);
    m_connections.erase(found);
    if (kept->is_open_page())
        m_handlers.on_pages(pages());
    if (m_stopped && m_connections.empty())
        m_goodbye.cancel();
}

std::size_t HttpServer::pages() const noexcept
{
    return static_cast<std::size_t>(std::ranges::count_if(m_connections, [](auto const& one) { return one.second->is_open_page(); }));
}

void HttpServer::send(std::string message)
{
    m_last_sent = std::make_shared<std::string const>(std::move(message));
    for (auto const& [key, connection] : m_connections)
        if (connection->is_open_page())
            connection->page()->send(connection, m_last_sent);
}

void HttpServer::keep_pages(std::function<bool(Owner const&)> const& stays)
{
    for (auto const& [key, connection] : m_connections)
        if (connection->is_open_page() && !stays(connection->page()->owner()))
            connection->page()->close(connection, websocket::close_reason{websocket::close_code{session_over}, "the session is over"});
}

void HttpServer::stop()
{
    if (std::exchange(m_stopped, true))
        return;
    error_code ignored;
    (void)m_acceptor.close(ignored);
    m_accept_retry.cancel();
    bool any = false;
    for (auto const& [key, connection] : m_connections)
        if (connection->is_open_page())
        {
            any = true;
            connection->page()->close(connection, {websocket::close_code::going_away, "the server stops"});
        }
        else if (connection->is_answering())
            any = true; // the one who asked for the stop is told that it is under way: it ends by itself after its reply
        else
            connection->drop();
    if (!any)
        return;
    m_goodbye.expires_after(m_limits.goodbye);
    m_goodbye.async_wait([this](error_code const& error) {
        if (error)
            return;
        for (auto const& [key, connection] : m_connections)
            connection->drop();
    });
}

} // namespace cm::web
