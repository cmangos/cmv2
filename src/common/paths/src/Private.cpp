// SPDX-License-Identifier: MIT
#include "Private.h"

#include <cm/paths/Paths.h>
#include <cm/paths/Private.h>

#include <atomic>
#include <cstdint>
#include <format>
#include <fstream>
#include <random>
#include <system_error>

namespace cm::paths
{

namespace fs = std::filesystem;

namespace
{

cm::expected<bool, std::string> write(fs::path const& path, std::string_view content, bool replace)
{
    // A name of its own, in the same folder: other programs may be writing the same file.
    static std::atomic<std::uint32_t> counter{0};
    auto temporary = path;
    temporary += std::format(".{:08x}.{}.tmp", std::random_device{}(), counter.fetch_add(1));
    if (auto const written = detail::write_new(temporary, content); !written)
        return cm::unexpected(written.error());
    auto const done = detail::put(temporary, path, replace);
    if (!done || !*done)
    {
        std::error_code ignored;
        fs::remove(temporary, ignored);
    }
    return done;
}

} // namespace

std::string detail::system_error(std::string_view what, fs::path const& path, int error)
{
    return std::format("{} {}: {}", what, to_utf8(path), std::system_category().message(error));
}

cm::expected<void, std::string> write_private(fs::path const& path, std::string_view content)
{
    if (auto const done = write(path, content, true); !done)
        return cm::unexpected(done.error());
    return {};
}

cm::expected<bool, std::string> create_private(fs::path const& path, std::string_view content)
{
    return write(path, content, false);
}

cm::expected<std::string, std::string> read_private(fs::path const& path, std::size_t max_size)
{
    std::error_code error;
    if (!fs::is_regular_file(path, error))
        return cm::unexpected(std::format("{} is not a file that can be read", to_utf8(path)));
    if (open_to_others(path))
        return cm::unexpected(std::format("{} may be read or written by other users: only its owner should", to_utf8(path)));
    std::ifstream in{path, std::ios::binary};
    std::string content(max_size + 1, '\0');
    if (!in || (in.read(content.data(), static_cast<std::streamsize>(content.size())), in.bad()))
        return cm::unexpected(std::format("cannot read {}", to_utf8(path)));
    auto const size = static_cast<std::size_t>(in.gcount());
    if (size > max_size)
        return cm::unexpected(std::format("{} is longer than {} bytes", to_utf8(path), max_size));
    content.resize(size);
    return content;
}

cm::expected<void, std::string> make_private_dir(fs::path const& dir)
{
    std::error_code error;
    if (dir.empty() || fs::is_directory(dir, error))
        return {};
    if (dir.has_parent_path() && dir.parent_path() != dir)
        if (auto const parent = make_private_dir(dir.parent_path()); !parent)
            return parent;
    if (auto const made = detail::new_dir(dir); !made)
        return made;
    if (!fs::is_directory(dir, error))
        return cm::unexpected(std::format("{} exists and is not a folder", to_utf8(dir)));
    return {};
}

} // namespace cm::paths
