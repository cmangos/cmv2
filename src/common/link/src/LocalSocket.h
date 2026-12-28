// SPDX-License-Identifier: MIT
// The local socket beside the port of a server: <the folder of the user>/<port>.sock (cm::paths::shared_dir).
#pragma once

#include <boost/asio/any_io_executor.hpp>
#include <boost/asio/ip/address.hpp>
#include <boost/asio/local/stream_protocol.hpp>

#include <cstdint>
#include <filesystem>
#include <optional>

namespace cm::link::detail
{

using Local = boost::asio::local::stream_protocol;

// Whether this is an address of this machine.
[[nodiscard]] bool is_this_machine(const boost::asio::ip::address& address);

// Where a client finds the local socket of the server of this port. Nothing when there is none.
[[nodiscard]] std::optional<Local::endpoint> find_local(std::uint16_t port);

// The server's side: listens there. Empty when it cannot be (a server without one works by the network): the folder is not ours,
// another server of this user answers there already...
struct LocalDoor
{
    std::optional<Local::acceptor> acceptor;
    std::filesystem::path path; // to be removed at the end
};
[[nodiscard]] LocalDoor open_local(const boost::asio::any_io_executor& executor, std::uint16_t port);

} // namespace cm::link::detail
