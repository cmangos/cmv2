// SPDX-License-Identifier: MIT
#include <cm/admin/Client.h>

#include <cm/admin/Socket.h>
#include <cm/paths/Paths.h>

#include <boost/asio/io_context.hpp>
#include <boost/asio/local/stream_protocol.hpp>
#include <boost/asio/read_until.hpp>
#include <boost/asio/write.hpp>

#include <deque>
#include <format>

namespace cm::admin
{

namespace asio = boost::asio;
using local = asio::local::stream_protocol;
using boost::system::error_code;

void exchange_all(std::span<Exchange> exchanges, std::chrono::milliseconds timeout)
{
    // What the reads write in goes last: Windows writes there until the socket is closed, even once nobody waits any more.
    std::deque<std::string> buffers;
    std::deque<bool> done;
    asio::io_context io;
    std::deque<local::socket> sockets; // closed before the io_context goes
    for (auto& exchange : exchanges)
    {
        auto& socket = sockets.emplace_back(io);
        auto& buffer = buffers.emplace_back();
        auto& finished = done.emplace_back(false);
        error_code ec;
        {
            // A local connect does not wait: done here, one at a time (SocketName may change the working directory).
            SocketName const name{exchange.socket};
            if (!name.ok())
            {
                exchange.reply = cm::unexpected(std::format("cannot enter {}", cm::paths::to_utf8(exchange.socket.parent_path())));
                finished = true;
                continue;
            }
            (void)socket.connect(local::endpoint{name.name()}, ec);
        }
        if (ec)
        {
            exchange.reply = cm::unexpected(std::format("cannot reach {}: {}", cm::paths::to_utf8(exchange.socket), ec.message()));
            finished = true;
            continue;
        }
        exchange.connected = true;
        asio::async_write(socket, asio::buffer(exchange.request),
            [&exchange, &socket, &buffer, &finished](error_code const& write_ec, std::size_t) {
                if (write_ec)
                {
                    exchange.reply = cm::unexpected(
                        std::format("{} closed the connection: {}", exchange.service, write_ec.message()));
                    finished = true;
                    return;
                }
                asio::async_read_until(socket, asio::dynamic_buffer(buffer, max_reply_size + 1), '\n',
                    [&exchange, &buffer, &finished](error_code const& read_ec, std::size_t size) {
                        finished = true;
                        if (read_ec)
                        {
                            exchange.reply = cm::unexpected(
                                std::format("{} closed the connection: {}", exchange.service, read_ec.message()));
                            return;
                        }
                        buffer.resize(size - 1);
                        exchange.reply = std::move(buffer);
                    });
            });
    }
    io.run_for(timeout);
    for (std::size_t i = 0; i < exchanges.size(); ++i)
    {
        if (!done[i])
            exchanges[i].reply = cm::unexpected(std::format("no answer from {} within {} s", exchanges[i].service,
                std::chrono::duration_cast<std::chrono::seconds>(timeout).count()));
    }
}

cm::expected<Answer, std::string> ask(std::filesystem::path const& data_dir, Service service,
    Request const& request, std::chrono::milliseconds timeout)
{
    Exchange exchange{socket_path(data_dir, service), to_string(service),
        encode_request(request)};
    exchange_all(std::span{&exchange, 1}, timeout);
    if (!exchange.reply)
        return cm::unexpected(std::move(exchange.reply).error());
    auto reply = parse_reply(*exchange.reply);
    if (!reply)
        return cm::unexpected(std::format("unreadable reply from {} ({})", to_string(service), reply.error()));
    return Answer{std::move(*exchange.reply), std::move(*reply)};
}

} // namespace cm::admin
