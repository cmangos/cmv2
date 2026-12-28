// SPDX-License-Identifier: MIT
#include "web/server/Pages.h"

#include <cm/paths/Paths.h>

#include <algorithm>
#include <array>
#include <format>
#include <fstream>
#include <functional>
#include <optional>
#include <sstream>
#include <system_error>
#include <utility>
#include <vector>

namespace cm::web
{

namespace fs = std::filesystem;

namespace
{

constexpr std::size_t max_files = 512;
constexpr std::uint64_t max_bytes = std::uint64_t{32} << 20U;

std::optional<std::string_view> type_of(std::string_view name) noexcept
{
    constexpr std::array<std::pair<std::string_view, std::string_view>, 9> types{{
        {".html", "text/html; charset=utf-8"},
        {".js", "text/javascript; charset=utf-8"},
        {".css", "text/css; charset=utf-8"},
        {".svg", "image/svg+xml"},
        {".png", "image/png"},
        {".ico", "image/x-icon"},
        {".woff2", "font/woff2"},
        {".txt", "text/plain; charset=utf-8"}, // the notices of what the page is made of
        {".webmanifest", "application/manifest+json"},
    }};
    for (auto const& [end, type] : types)
        if (name.ends_with(end))
            return type;
    return std::nullopt;
}

struct Found
{
    std::string name; // "/assets/x.js"
    fs::path file;
    std::uint64_t size = 0;
    fs::file_time_type::rep date = 0;
};

std::vector<Found> list(fs::path const& dir)
{
    std::vector<Found> out;
    std::error_code error;
    for (fs::recursive_directory_iterator at{dir, error}, end; !error && at != end; at.increment(error))
    {
        std::error_code one;
        if (!at->is_regular_file(one) || at->is_symlink(one))
            continue;
        auto name = "/" + cm::paths::to_utf8(at->path().lexically_relative(dir));
        std::ranges::replace(name, '\\', '/');
        if (!type_of(name))
            continue;
        out.push_back({std::move(name), at->path(), at->file_size(one), at->last_write_time(one).time_since_epoch().count()});
        if (out.size() > max_files)
            break;
    }
    std::ranges::sort(out, {}, &Found::name);
    return out;
}

} // namespace

cm::expected<PageFiles, std::string> read_pages(fs::path const& dir)
{
    auto const found = list(dir);
    auto const shown = cm::paths::to_utf8(dir);
    if (std::ranges::find(found, "/index.html", &Found::name) == found.end())
        return cm::unexpected(std::format("no page in {} (it has no index.html)", shown));
    std::uint64_t bytes = 0;
    for (auto const& one : found)
        bytes += one.size;
    if (found.size() > max_files || bytes > max_bytes)
        return cm::unexpected(std::format("{} holds more than a page: {} files, {} bytes", shown, found.size(), bytes));
    PageFiles out;
    for (auto const& one : found)
    {
        std::ifstream in{one.file, std::ios::binary};
        std::stringstream content;
        content << in.rdbuf();
        if (!in)
            return cm::unexpected(std::format("cannot read {}", cm::paths::to_utf8(one.file)));
        out[one.name] = std::make_shared<PageFile const>(
            PageFile{std::move(content).str(), type_of(one.name).value_or("application/octet-stream"), one.name.starts_with("/assets/")});
    }
    out["/"] = out["/index.html"];
    return out;
}

std::uint64_t look_of(fs::path const& dir)
{
    std::uint64_t out = 0;
    auto const mix = [&out](std::uint64_t value) { out = (out ^ value) * 0x100000001B3ULL + 0x9E3779B97F4A7C15ULL; };
    for (auto const& one : list(dir))
    {
        mix(std::hash<std::string>{}(one.name));
        mix(one.size);
        mix(static_cast<std::uint64_t>(one.date));
    }
    return out;
}

} // namespace cm::web
