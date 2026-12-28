// SPDX-License-Identifier: MIT
// What each system says about a local socket and who is at its other end. PeerPosix.cpp, PeerWindows.cpp.
#pragma once

#include <boost/asio/local/stream_protocol.hpp>

#include <filesystem>
#include <string>

namespace cm::admin
{

// Whether this file is the one of a socket.
[[nodiscard]] bool is_socket_file(std::filesystem::path const& path);

// While it lives, what this program creates is for its user alone. (Windows: nothing; the file is closed to the others before
// anybody can connect.)
class PrivateByDefault
{
public:
    PrivateByDefault() noexcept;
    ~PrivateByDefault();
    PrivateByDefault(PrivateByDefault const&) = delete;
    PrivateByDefault& operator=(PrivateByDefault const&) = delete;

private:
    [[maybe_unused]] unsigned m_before = 0;
};

struct Peer
{
    std::string user; // its name; ours when the system does not say
    bool ours = true; // false: another user's, for sure
};
[[nodiscard]] Peer peer_of(boost::asio::local::stream_protocol::socket::native_handle_type socket);

// The name of the user this program runs as. Never empty.
[[nodiscard]] std::string own_user();

} // namespace cm::admin
