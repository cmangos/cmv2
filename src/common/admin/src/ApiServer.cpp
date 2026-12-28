// SPDX-License-Identifier: MIT
#include <cm/admin/ApiServer.h>

#include "Peer.h"

#include <cm/paths/Paths.h>
#include <cm/paths/Private.h>

#include <boost/asio/post.hpp>
#include <boost/asio/read_until.hpp>
#include <boost/asio/write.hpp>
#include <boost/json/serialize.hpp>

#include <array>
#include <chrono>
#include <deque>
#include <map>
#include <exception>
#include <format>
#include <optional>
#include <string_view>
#include <system_error>
#include <utility>


namespace cm::admin
{

namespace asio = boost::asio;
namespace json = boost::json;
using local = asio::local::stream_protocol;
using boost::system::error_code;

// One client of the API: reads a line, answers it, reads the next; and sends the events of its subscriptions
// (Envelope.h) between the replies. Everything it writes goes through one queue, written in order.
class ApiServer::Connection : public std::enable_shared_from_this<Connection>
{
public:
    // Events wait at most this much to be written; past it, an event is not sent (the subscription counts it). Replies
    // are always queued: one request is answered at a time, and the next one is read only while the queue is short.
    static constexpr std::size_t max_backlog = std::size_t{1} << 20U;

    Connection(ApiServer& server, local::socket socket, Caller caller)
        : m_server(server), m_socket(std::move(socket)), m_caller(std::move(caller))
    {
    }

    void start() { read(); }

    // `deferred`: called from an event being sent (the subscription's own code is running): its end runs right after,
    // on the server's thread, never inside it.
    void close(bool deferred = false)
    {
        if (m_closed)
            return;
        m_closed = true;
        error_code ec;
        (void)m_socket.shutdown(local::socket::shutdown_both, ec);
        (void)m_socket.close(ec);
        // Its subscriptions end with it.
        auto subscriptions = std::move(m_subscriptions);
        m_subscriptions.clear();
        auto end = [subscriptions = std::move(subscriptions)] {
            for (auto const& [key, cancel] : subscriptions)
            {
                if (cancel)
                    cancel();
            }
        };
        if (deferred)
            asio::post(m_socket.get_executor(), std::move(end));
        else
            end();
    }

    [[nodiscard]] bool closed() const noexcept { return m_closed; }

private:
    void read()
    {
        m_reading = true;
        asio::async_read_until(m_socket, asio::dynamic_buffer(m_input, max_request_size + 1), '\n',
            [self = shared_from_this()](error_code const& ec, std::size_t size) { self->on_line(ec, size); });
    }

    // The next request is read once the one before is answered and what waits to be written is short.
    void read_on()
    {
        if (!m_closed && !m_reading && !m_waiting && !m_close_after && m_backlog <= max_backlog)
            read();
    }

    void on_line(error_code const& ec, std::size_t size)
    {
        m_reading = false;
        if (m_closed)
            return;
        if (ec == asio::error::not_found)
        {
            // Over the limit without a newline: answer, then hang up (the stream cannot be resynchronised).
            m_server.m_log.warning("api: {}: request over {} bytes: connection closed", m_caller.name,
                max_request_size);
            m_close_after = true;
            send(encode_reply(nullptr, cm::unexpected(make_error(code::too_large,
                                           std::format("a request is at most {} bytes", max_request_size)))),
                false);
            return;
        }
        if (ec)
        {
            close(); // the client left
            return;
        }
        std::string line{m_input.data(), size - 1};
        m_input.erase(0, size);
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (line.empty())
            return read_on();
        ++m_server.m_requests;
        m_waiting = true;
        // The reply may come later (a command that waits for other processes): the next request is read after it.
        try
        {
            auto request = parse_request(line);
            if (request && request->op == Op::sub)
                subscribe(*request);
            else if (request && request->op == Op::unsub)
                unsubscribe(*request);
            else
                m_server.m_dispatcher.handle_line_async(line, m_caller,
                    [self = shared_from_this()](std::string reply) { self->answer(std::move(reply)); });
        }
        catch (std::exception const& e)
        {
            // Out of memory while encoding: nothing sensible to answer.
            m_server.m_log.error("api: {}: {}", m_caller.name, e.what());
            close();
        }
    }

    void subscribe(Request const& request)
    {
        auto key = json::serialize(request.id);
        if (m_subscriptions.contains(key))
            return answer(encode_reply(request.id, cm::unexpected(make_error(code::conflict,
                                                       "a subscription with this id is open: another id"))));
        if (m_subscriptions.size() >= max_subscriptions)
            return answer(encode_reply(request.id,
                cm::unexpected(make_error(code::unavailable, std::format("at most {} subscriptions on one "
                                                                         "connection",
                                                                 max_subscriptions)))));
        m_subscriptions.emplace(key, nullptr); // its place, until it is answered
        std::weak_ptr<Connection> const weak = weak_from_this();
        auto emit = [weak, key, sub = request.id](std::string_view name, json::value const& data) {
            auto const self = weak.lock();
            if (!self || self->m_closed || !self->m_subscriptions.contains(key))
                return false; // ended (unsub, the client gone): nothing more is sent
            return self->send(encode_event(sub, name, data), true);
        };
        m_server.m_dispatcher.subscribe(request, m_caller, std::move(emit),
            [weak, key = std::move(key), id = request.id](Result result, Dispatcher::Cancel cancel) {
                auto const self = weak.lock();
                if (!self || self->m_closed || !self->m_subscriptions.contains(key))
                {
                    if (result && cancel)
                        cancel(); // the client left before it was answered
                    return;
                }
                if (result)
                    self->m_subscriptions[key] = std::move(cancel);
                else
                    self->m_subscriptions.erase(key);
                self->answer(encode_reply(id, result));
            });
    }

    void unsubscribe(Request const& request)
    {
        auto const it = m_subscriptions.find(json::serialize(request.sub));
        if (it == m_subscriptions.end() || !it->second)
            return answer(encode_reply(request.id,
                cm::unexpected(make_error(code::not_found, "no such subscription open on this connection"))));
        auto cancel = std::move(it->second);
        m_subscriptions.erase(it);
        cancel();
        answer(encode_reply(request.id, json::value(json::object{{"ended", true}})));
    }

    // The reply to the request being handled.
    void answer(std::string reply)
    {
        if (m_closed || !m_waiting)
            return;
        m_waiting = false;
        send(std::move(reply), false);
        read_on();
    }

    // Queues a line; an event is not queued past max_backlog (false). A client whose queue has not come down to half of
    // it since one was refused, for longer than the stall limit, reads nothing: disconnected (its subscriptions end).
    bool send(std::string line, bool event)
    {
        if (m_closed)
            return false;
        if (event)
        {
            auto const now = std::chrono::steady_clock::now();
            if (m_full_since && now - *m_full_since > m_server.m_stall_limit)
            {
                m_server.m_log.warning("api: {}: has not read its events for {} s: disconnected, its subscriptions end",
                                       m_caller.name,
                                       std::chrono::duration_cast<std::chrono::seconds>(now - *m_full_since).count());
                close(true);
                return false;
            }
            if (m_backlog > max_backlog)
            {
                if (!m_full_since)
                    m_full_since = now;
                return false;
            }
        }
        m_backlog += line.size();
        m_queue.push_back(std::move(line));
        if (!m_writing)
            write_next();
        return true;
    }

    void write_next()
    {
        if (m_queue.empty())
        {
            m_writing = false;
            m_full_since.reset(); // it took everything
            if (m_close_after)
                close();
            else
                read_on();
            return;
        }
        m_writing = true;
        m_output = std::move(m_queue.front());
        m_queue.pop_front();
        asio::async_write(m_socket, asio::buffer(m_output), [self = shared_from_this()](error_code const& ec, std::size_t) {
            if (self->m_closed)
                return;
            self->m_backlog -= self->m_output.size();
            if (ec)
            {
                self->close();
                return;
            }
            if (self->m_backlog <= max_backlog / 2)
                self->m_full_since.reset(); // it reads: slowly maybe, but it reads
            self->read_on(); // the next request (an unsub) is read even while events keep coming
            self->write_next();
        });
    }

    ApiServer& m_server;
    local::socket m_socket;
    Caller m_caller;
    std::string m_input;
    std::string m_output;           // being written
    std::deque<std::string> m_queue; // to write after it
    std::size_t m_backlog = 0;       // bytes of m_output and m_queue
    // An event was refused since, and the queue has not been empty since then.
    std::optional<std::chrono::steady_clock::time_point> m_full_since;
    std::map<std::string, Dispatcher::Cancel> m_subscriptions; // by the id of their request, serialised
    bool m_reading = false;
    bool m_writing = false;
    bool m_waiting = false;     // a request is being answered
    bool m_close_after = false; // closed once its last line is written
    bool m_closed = false;
};

ApiServer::ApiServer(asio::io_context& io, Dispatcher const& dispatcher, log::Log& log)
    : m_acceptor(io), m_accept_retry(io), m_dispatcher(dispatcher), m_log(log)
{
}

ApiServer::~ApiServer()
{
    try
    {
        stop();
    }
    catch (...) // NOLINT(bugprone-empty-catch): nothing more to do on the way out
    {
    }
}

cm::expected<void, std::string> ApiServer::listen(std::filesystem::path const& path)
{
    auto const shown = cm::paths::to_utf8(path);
    switch (probe_socket(path))
    {
    case SocketState::answers:
        return cm::unexpected(std::format("{} already runs on this data directory (it answers on {})", m_dispatcher.service(), shown));
    case SocketState::refused:
        return cm::unexpected(std::format("{} exists and cannot be reached (another user's?): remove it if {} does not run there", shown,
            m_dispatcher.service()));
    case SocketState::not_socket:
        return cm::unexpected(std::format("{} exists and is not a socket: move it away", shown));
    case SocketState::stale:
    {
        std::error_code fec;
        std::filesystem::remove(path, fec);
        if (fec)
            return cm::unexpected(std::format("cannot remove the old socket {}: {}", shown, fec.message()));
        m_log.info("api: removed {}, left by a server that stopped without cleaning up", shown);
        break;
    }
    case SocketState::absent:
        break;
    }

    error_code ec;
    if (m_acceptor.open(local{}, ec); ec)
        return cm::unexpected(std::format("cannot open the API socket: {}", ec.message()));
    {
        SocketName const name{path};
        if (!name.ok())
            return cm::unexpected(std::format("cannot enter {}", cm::paths::to_utf8(path.parent_path())));
        PrivateByDefault const only_ours;
        (void)m_acceptor.bind(local::endpoint{name.name()}, ec);
    }
    if (ec)
        return cm::unexpected(std::format("cannot bind the API socket {}: {}", shown, ec.message()));
    m_path = path;
    // Nobody can connect before listen(): from the first instant, only our user gets in.
    if (auto const closed = cm::paths::make_private(path); !closed)
        return closed;
    if (m_acceptor.listen(asio::socket_base::max_listen_connections, ec); ec)
        return cm::unexpected(std::format("cannot listen on the API socket {}: {}", shown, ec.message()));
    accept_next();
    return {};
}

void ApiServer::stop()
{
    if (m_stopped)
        return;
    m_stopped = true;
    error_code ec;
    (void)m_acceptor.close(ec);
    m_accept_retry.cancel();
    for (auto const& weak : m_connections)
    {
        if (auto const connection = weak.lock())
            connection->close();
    }
    m_connections.clear();
    if (!m_path.empty())
    {
        std::error_code fec;
        std::filesystem::remove(m_path, fec);
        m_path.clear();
    }
}

std::size_t ApiServer::open_connections() const noexcept
{
    std::size_t count = 0;
    for (auto const& weak : m_connections)
    {
        if (auto const connection = weak.lock(); connection && !connection->closed())
            ++count;
    }
    return count;
}

void ApiServer::accept_next()
{
    if (m_stopped)
        return;
    m_acceptor.async_accept(
        [this](error_code const& ec, local::socket socket) { on_accept(ec, std::move(socket)); });
}

void ApiServer::on_accept(error_code const& ec, local::socket socket)
{
    if (m_stopped || ec == asio::error::operation_aborted)
        return;
    if (ec)
    {
        // Out of descriptors, most likely: the pending connection stays in the queue; try again a little later.
        m_log.warning("api: accept failed: {}", ec.message());
        m_accept_retry.expires_after(std::chrono::milliseconds{200});
        m_accept_retry.async_wait([this](error_code const& wait_ec) {
            if (!wait_ec)
                accept_next();
        });
        return;
    }
    std::erase_if(m_connections, [](auto const& weak) {
        auto const connection = weak.lock();
        return !connection || connection->closed();
    });
    error_code ignored;
    if (m_connections.size() >= max_connections)
    {
        m_log.warning("api: {} connections already open: one more refused", max_connections);
        (void)socket.close(ignored);
        accept_next();
        return;
    }
    auto const peer = peer_of(socket.native_handle());
    if (!peer.ours)
    {
        m_log.warning("api: connection from {} refused (only {} may administer)", peer.user, own_user());
        (void)socket.close(ignored);
        accept_next();
        return;
    }
    auto connection = std::make_shared<Connection>(*this, std::move(socket), Caller{peer.user});
    m_connections.push_back(connection);
    connection->start();
    accept_next();
}

} // namespace cm::admin
