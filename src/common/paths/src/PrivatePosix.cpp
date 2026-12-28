// SPDX-License-Identifier: MIT
#include "Private.h"

#include <cm/paths/Private.h>

#include <cerrno>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace cm::paths
{

namespace detail
{

cm::expected<void, std::string> write_new(std::filesystem::path const& path, std::string_view content)
{
    int const fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0)
        return cm::unexpected(system_error("cannot create", path, errno));
    int error = 0;
    while (error == 0 && !content.empty())
    {
        auto const written = ::write(fd, content.data(), content.size());
        if (written >= 0)
            content.remove_prefix(static_cast<std::size_t>(written));
        else if (errno != EINTR)
            error = errno;
    }
    if (error == 0 && ::fsync(fd) != 0)
        error = errno;
    if (::close(fd) != 0 && error == 0)
        error = errno;
    if (error == 0)
        return {};
    ::unlink(path.c_str());
    return cm::unexpected(system_error("cannot write", path, error));
}

cm::expected<bool, std::string> put(std::filesystem::path const& file, std::filesystem::path const& name, bool replace)
{
    if (replace)
    {
        if (::rename(file.c_str(), name.c_str()) != 0)
            return cm::unexpected(system_error("cannot write", name, errno));
        return true;
    }
    if (::link(file.c_str(), name.c_str()) != 0) // never replaces
    {
        if (errno == EEXIST)
            return false;
        return cm::unexpected(system_error("cannot write", name, errno));
    }
    ::unlink(file.c_str());
    return true;
}

cm::expected<void, std::string> new_dir(std::filesystem::path const& dir)
{
    if (::mkdir(dir.c_str(), 0700) != 0 && errno != EEXIST)
        return cm::unexpected(system_error("cannot create", dir, errno));
    return {};
}

} // namespace detail

bool open_to_others(std::filesystem::path const& path)
{
    struct stat info{};
    return ::stat(path.c_str(), &info) == 0 && (info.st_mode & 077U) != 0;
}

cm::expected<void, std::string> make_private(std::filesystem::path const& path)
{
    struct stat info{};
    if (::stat(path.c_str(), &info) != 0 || ::chmod(path.c_str(), S_ISDIR(info.st_mode) ? 0700 : 0600) != 0)
        return cm::unexpected(detail::system_error("cannot take from the other users", path, errno));
    return {};
}

cm::expected<std::filesystem::path, std::string> shared_dir()
{
    // Not TMPDIR, nor XDG_RUNTIME_DIR: they are not the same for a service and for a terminal.
    std::filesystem::path dir = "/tmp/cm-" + std::to_string(::geteuid());
    if (auto const made = detail::new_dir(dir); !made)
        return cm::unexpected(made.error());
    // Anybody may make a folder of that name there before us.
    struct stat info{};
    if (::lstat(dir.c_str(), &info) != 0)
        return cm::unexpected(detail::system_error("cannot look at", dir, errno));
    if (!S_ISDIR(info.st_mode) || info.st_uid != ::geteuid() || (info.st_mode & 077U) != 0)
        return cm::unexpected(dir.string() + " is not a private folder of this user");
    return dir;
}

} // namespace cm::paths
