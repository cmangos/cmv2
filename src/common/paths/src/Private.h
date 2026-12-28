// SPDX-License-Identifier: MIT
// What each system does its own way, for Private.cpp.
#pragma once

#include <cm/bytes/Expected.h>

#include <filesystem>
#include <string>
#include <string_view>

namespace cm::paths::detail
{

// "<what> <path>: <the system's words for `error`>"
[[nodiscard]] std::string system_error(std::string_view what, std::filesystem::path const& path, int error);

// A new private file with this content, on the disk when it returns. Nothing is left of it after an error.
[[nodiscard]] cm::expected<void, std::string> write_new(std::filesystem::path const& path, std::string_view content);
// Gives the file its name. False when another has it already (never with `replace`): the file keeps the one it had.
[[nodiscard]] cm::expected<bool, std::string> put(std::filesystem::path const& file, std::filesystem::path const& name, bool replace);
// Creates one private folder, whose parent exists. One that exists is not an error.
[[nodiscard]] cm::expected<void, std::string> new_dir(std::filesystem::path const& dir);

} // namespace cm::paths::detail
