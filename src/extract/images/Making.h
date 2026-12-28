// SPDX-License-Identifier: MIT
// What the icons and the maps have in common: the work shared between threads, the files and their names.
#pragma once

#include "extract/Part.h"
#include "extract/client/Table.h"
#include "extract/images/Image.h"

#include <cm/bytes/Expected.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cm::extract
{

using Done = cm::expected<void, std::string>;

// work(0) to work(count - 1), each once, shared between context.threads threads, this one included. Stops at the first
// error, and answers it; "stopped" (without more) when context.stop says so. What a work throws is thrown here, once all have ended.
[[nodiscard]] Done share(PartContext const& context, std::size_t count, std::function<Done(std::size_t)> const& work);

[[nodiscard]] Done check_options(double scale, std::uint32_t colors);

// In 1.12.1 the pictures are in an archive of their own, that a client may lack: an error says so.
[[nodiscard]] Done check_pictures(ClientFiles const& client);

// A table of the client, with the bytes it reads: moved, never copied.
struct ReadTable
{
    Bytes bytes;
    Table table;
};
// An error when its records are not of this size, in bytes: they would be read wrong.
[[nodiscard]] cm::expected<ReadTable, std::string> read_table(ClientFiles const& client, std::string const& name,
                                                              std::uint32_t record_size);

[[nodiscard]] Done write_file(std::filesystem::path const& path, std::span<const std::uint8_t> bytes);
[[nodiscard]] Done write_file(std::filesystem::path const& path, std::string_view text);
[[nodiscard]] Done write_png(std::filesystem::path const& path, Image const& image, std::uint32_t colors);

// The name of a file, without its extension, from any text: a-z, 0-9, '-' and '_' only, so that it stays in its directory;
// none of those that Windows keeps for itself ("con", "nul"...), which take a '_' at their end. Empty when the text is, or
// is too long.
[[nodiscard]] std::string file_name(std::string_view text);

// As a string of JSON, with its quotes. The client's names are ASCII: another byte becomes '?'.
[[nodiscard]] std::string json_text(std::string_view text);

// "a, b, c and 12 more"
[[nodiscard]] std::string some_of(std::vector<std::string> const& names);

} // namespace cm::extract
