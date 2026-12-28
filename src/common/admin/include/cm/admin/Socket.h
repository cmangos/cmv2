// SPDX-License-Identifier: MIT
// The local API's socket file, seen from either side: reaching a long path, and whether a service answers on it.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace cm::admin
{

// The address of a Unix socket holds about 100 bytes, and Windows does not say in which encoding: a path that is longer, or not
// plain ASCII, is reached by its file name, from its directory. While
// this object lives, the working directory may be that directory (restored when it goes). For the moments of
// bind() and connect() only, in a single thread.
class SocketName
{
public:
    explicit SocketName(std::filesystem::path const& path);
    SocketName(SocketName const&) = delete;
    SocketName& operator=(SocketName const&) = delete;
    ~SocketName();

    // False when the directory could not be entered.
    [[nodiscard]] bool ok() const noexcept { return m_ok; }
    [[nodiscard]] std::string const& name() const noexcept { return m_name; }

private:
    std::string m_name;
    std::filesystem::path m_saved_dir;
    bool m_ok = true;
};

// Whether a service answers on this socket file right now (the command line's "is the server running?").
enum class SocketState : std::uint8_t
{
    absent,   // no file: no server
    stale,    // a file nobody listens on: a server died
    answers,  // a server runs
    refused,  // the file exists but cannot be reached (permissions: another user's server)
    not_socket,
};
[[nodiscard]] SocketState probe_socket(std::filesystem::path const& path);

} // namespace cm::admin
