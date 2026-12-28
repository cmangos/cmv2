// SPDX-License-Identifier: MIT
// The built page (web/ at the root of the sources), whole in memory: a request names a file that was read, never a path.
#pragma once

#include <cm/bytes/Expected.h>

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <string_view>

namespace cm::web
{

struct PageFile
{
    std::string content;
    std::string_view type;        // "text/html; charset=utf-8"
    bool never_changes = false;   // its name holds a fingerprint of its content
};

// "/index.html", "/assets/index-3f2a.js"... "/" is index.html.
using PageFiles = std::map<std::string, std::shared_ptr<PageFile const>, std::less<>>;

// Only files of the kinds a page is made of, at most 512 of them and 32 MiB in all. An error: there is no page there.
[[nodiscard]] cm::expected<PageFiles, std::string> read_pages(std::filesystem::path const& dir);

// Changes when the folder does (names, sizes, dates).
[[nodiscard]] std::uint64_t look_of(std::filesystem::path const& dir);

} // namespace cm::web
