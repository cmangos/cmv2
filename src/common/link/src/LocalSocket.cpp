// SPDX-License-Identifier: MIT
#include "LocalSocket.h"

#include <cm/paths/Private.h>

#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/udp.hpp>

#include <string>
#include <system_error>

namespace cm::link::detail
{

namespace asio = boost::asio;

namespace
{

std::optional<std::filesystem::path> path_of(std::uint16_t port)
{
    auto const dir = cm::paths::shared_dir();
    if (!dir)
        return std::nullopt;
    auto path = *dir / (std::to_string(port) + ".sock");
    if (path.native().size() > 100) // what the address of a local socket holds on every system
        return std::nullopt;
    return path;
}

// Whether a server is there. It may be too busy to take us: it is there all the same.
bool answers(const Local::endpoint& endpoint)
{
    asio::io_context io;
    Local::socket socket{io};
    boost::system::error_code error;
    (void)socket.open(endpoint.protocol(), error);
    (void)socket.non_blocking(true, error);
    (void)socket.connect(endpoint, error);
    return !error || error == asio::error::would_block || error == asio::error::try_again || error == asio::error::in_progress;
}

} // namespace

bool is_this_machine(const asio::ip::address& address)
{
    if (address.is_loopback())
        return true;
    // Only an address of ours can be bound. Nothing is sent.
    asio::io_context io;
    asio::ip::udp::socket socket{io};
    asio::ip::udp::endpoint const endpoint{address, 0};
    boost::system::error_code error;
    (void)socket.open(endpoint.protocol(), error);
    if (!error)
        (void)socket.bind(endpoint, error);
    return !error && !address.is_unspecified();
}

std::optional<Local::endpoint> find_local(std::uint16_t port)
{
    auto const path = path_of(port);
    std::error_code error;
    // symlink_status: Windows cannot follow the file of a socket.
    if (!path || !std::filesystem::exists(std::filesystem::symlink_status(*path, error)))
        return std::nullopt;
    return Local::endpoint{path->string()};
}

LocalDoor open_local(const asio::any_io_executor& executor, std::uint16_t port)
{
    LocalDoor door;
    auto const path = path_of(port);
    if (!path)
        return door;
    Local::endpoint const endpoint{path->string()};
    if (find_local(port))
    {
        // One program has a port, but another may have the same one on another address of this machine.
        if (answers(endpoint))
            return door;
        std::error_code ignored;
        std::filesystem::remove(*path, ignored); // left by a server that died
    }
    boost::system::error_code error;
    Local::acceptor acceptor{executor};
    (void)acceptor.open(endpoint.protocol(), error);
    if (!error)
        (void)acceptor.bind(endpoint, error);
    if (error)
        return door;
    door.path = *path;
    (void)acceptor.listen(asio::socket_base::max_listen_connections, error);
    if (!error)
        door.acceptor.emplace(std::move(acceptor));
    return door;
}

} // namespace cm::link::detail
