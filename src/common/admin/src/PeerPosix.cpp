// SPDX-License-Identifier: MIT
#include "Peer.h"

#include <array>
#include <format>
#include <optional>

#include <pwd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

namespace cm::admin
{

namespace
{

// The user of the process at the other end, where the system says it.
std::optional<uid_t> peer_uid(int fd) noexcept
{
#if defined(__linux__)
    ucred credentials{};
    socklen_t size = sizeof credentials;
    if (::getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &credentials, &size) != 0)
        return std::nullopt;
    return credentials.uid;
#else
    uid_t uid = 0;
    gid_t gid = 0;
    if (::getpeereid(fd, &uid, &gid) != 0)
        return std::nullopt;
    return uid;
#endif
}

std::string user_name(uid_t uid)
{
    std::array<char, 1024> buffer{};
    passwd entry{};
    passwd* found = nullptr;
    if (::getpwuid_r(uid, &entry, buffer.data(), buffer.size(), &found) == 0 && found != nullptr && found->pw_name != nullptr &&
        *found->pw_name != '\0')
        return found->pw_name;
    return std::format("uid {}", uid);
}

} // namespace

bool is_socket_file(std::filesystem::path const& path)
{
    struct stat info{};
    return ::lstat(path.c_str(), &info) == 0 && S_ISSOCK(info.st_mode);
}

PrivateByDefault::PrivateByDefault() noexcept : m_before(::umask(0177)) {}

PrivateByDefault::~PrivateByDefault()
{
    ::umask(static_cast<mode_t>(m_before));
}

Peer peer_of(int socket)
{
    auto const uid = peer_uid(socket).value_or(::geteuid());
    return {user_name(uid), uid == ::geteuid()};
}

std::string own_user()
{
    return user_name(::geteuid());
}

} // namespace cm::admin
