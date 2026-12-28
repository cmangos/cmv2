// SPDX-License-Identifier: MIT
#include <cm/admin/Socket.h>

#include "Peer.h"

#include <cm/paths/Paths.h>

#include <boost/asio/io_context.hpp>
#include <boost/asio/local/stream_protocol.hpp>

#include <algorithm>
#include <system_error>

namespace cm::admin
{

namespace asio = boost::asio;
using local = asio::local::stream_protocol;
using boost::system::error_code;

namespace
{

constexpr std::size_t longest_name = 100; // sun_path: 108 bytes, 104 on macOS

} // namespace

SocketName::SocketName(std::filesystem::path const& path)
{
    auto const whole = cm::paths::to_utf8(path);
    if (whole.size() <= longest_name && std::ranges::all_of(whole, [](char c) { return static_cast<unsigned char>(c) < 0x80; }))
    {
        m_name = whole;
        return;
    }
    m_name = cm::paths::to_utf8(path.filename());
    std::error_code ec;
    m_saved_dir = std::filesystem::current_path(ec);
    if (!ec)
        std::filesystem::current_path(path.parent_path(), ec);
    m_ok = !ec;
}

SocketName::~SocketName()
{
    std::error_code ignored;
    if (!m_saved_dir.empty())
        std::filesystem::current_path(m_saved_dir, ignored);
}

SocketState probe_socket(std::filesystem::path const& path)
{
    std::error_code fec;
    auto const type = std::filesystem::symlink_status(path, fec).type();
    if (type == std::filesystem::file_type::not_found)
        return SocketState::absent;
    if (fec)
        return SocketState::refused; // it, or its folder, cannot even be looked at
    if (!is_socket_file(path))
        return SocketState::not_socket;
    asio::io_context io;
    local::socket socket{io};
    error_code ec;
    {
        SocketName const name{path};
        if (!name.ok())
            return SocketState::refused;
        (void)socket.connect(local::endpoint{name.name()}, ec);
    }
    if (!ec)
        return SocketState::answers;
    if (ec == asio::error::connection_refused)
        return SocketState::stale;
    if (ec == asio::error::access_denied || ec == asio::error::no_permission)
        return SocketState::refused;
    if (ec == boost::system::errc::no_such_file_or_directory)
        return SocketState::absent;
    return SocketState::stale;
}

} // namespace cm::admin
