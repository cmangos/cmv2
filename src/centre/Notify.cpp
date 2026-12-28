// SPDX-License-Identifier: MIT
#include "Notify.h"

#include <cm/supervise/Platform.h>

#include <cstdlib>
#include <cstring>
#include <format>

#ifdef __linux__
#include <cstddef>

#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace cm::centre
{

#ifdef __linux__

Notify::Notify()
{
    if (char const* const socket = std::getenv("NOTIFY_SOCKET"); socket != nullptr) // NOLINT(concurrency-mt-unsafe): before any thread
        m_socket = socket;
    ::unsetenv("NOTIFY_SOCKET"); // NOLINT(concurrency-mt-unsafe): the same
}

bool Notify::send(std::string_view state) const
{
    if (m_socket.empty() || m_socket.size() >= sizeof(sockaddr_un::sun_path))
        return false;
    if (m_socket.front() != '/' && m_socket.front() != '@')
        return false;
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    std::memcpy(address.sun_path, m_socket.data(), m_socket.size());
    if (address.sun_path[0] == '@')
        address.sun_path[0] = '\0'; // the abstract namespace
    auto const length = static_cast<socklen_t>(offsetof(sockaddr_un, sun_path) + m_socket.size());
    int const fd = ::socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return false;
    auto const sent = ::sendto(fd, state.data(), state.size(), MSG_NOSIGNAL,
                               reinterpret_cast<sockaddr const*>(&address), length);
    ::close(fd);
    return sent == static_cast<ssize_t>(state.size());
}

#else // systemd is Linux's

Notify::Notify() = default;

bool Notify::send(std::string_view /*state*/) const
{
    return false;
}

#endif

bool Notify::ready(std::string_view status) const
{
    return send(std::format("READY=1\nSTATUS={}\nMAINPID={}", status, supervise::platform::own_pid()));
}

bool Notify::status(std::string_view status) const
{
    return send(std::format("STATUS={}", status));
}

bool Notify::stopping(std::string_view status) const
{
    return send(std::format("STOPPING=1\nSTATUS={}", status));
}

} // namespace cm::centre
