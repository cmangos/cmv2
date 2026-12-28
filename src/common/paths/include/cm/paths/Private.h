// SPDX-License-Identifier: MIT
// Files that only their owner may read or write: a private key, the socket of the administration. 0600, and 0700 for a folder;
// on Windows, this user, the system and the administrators.
#pragma once

#include <cm/bytes/Expected.h>

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>

namespace cm::paths
{

// Writes the whole file, private from its first instant: a reader sees the old one or the new one, never a half.
[[nodiscard]] cm::expected<void, std::string> write_private(std::filesystem::path const& path, std::string_view content);
// The same for a file that must not exist: false when it does, and it is left as it is. Of several programs that make the same
// one together, a single one is told true.
[[nodiscard]] cm::expected<bool, std::string> create_private(std::filesystem::path const& path, std::string_view content);
// The whole file; an error when others may read or write it, or above `max_size` bytes.
[[nodiscard]] cm::expected<std::string, std::string> read_private(std::filesystem::path const& path, std::size_t max_size);

// Whether others than its owner may read or write this file, or folder.
[[nodiscard]] bool open_to_others(std::filesystem::path const& path);
// Takes it from the others.
[[nodiscard]] cm::expected<void, std::string> make_private(std::filesystem::path const& path);
// Creates the folder, and those above it that do not exist, private. One that exists is left as it is.
[[nodiscard]] cm::expected<void, std::string> make_private_dir(std::filesystem::path const& dir);

// A private folder that all the programs of this user find, whatever their data and their place: /tmp/cm-<user>, or
// C:\\ProgramData\\cm-<user> on Windows. Made when it is missing. Its path is short, and plain ASCII: a local socket fits in it. An
// error when it is somebody else's, or open to others.
[[nodiscard]] cm::expected<std::filesystem::path, std::string> shared_dir();

} // namespace cm::paths
