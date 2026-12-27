// SPDX-License-Identifier: MIT
// The port file: where a supervisor writes the port of its local link, so that its children follow it when it has to
// move (its port taken by another program while it restarted: Supervisor.h, `port`). One line, the port in decimal.
// The supervisor names the file in each launch block (the extra line `port_file`); SupervisedLink reads it before
// every attempt to reconnect. Written whole (a temporary file renamed over it), readable by its owner only.
#pragma once

#include <cm/bytes/Expected.h>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace cm::supervise
{

// The extra line of the launch block that names the port file.
inline constexpr std::string_view port_file_key = "port_file";
// Its usual name, in the supervisor's data directory (the supervisor's: the centre's).
inline constexpr std::string_view default_port_file = "supervisor.port";

[[nodiscard]] cm::expected<void, std::string> write_port_file(std::filesystem::path const& file, std::uint16_t port);
// The port written there; nothing if the file is missing or does not hold a port (1-65535).
[[nodiscard]] std::optional<std::uint16_t> read_port_file(std::filesystem::path const& file);

} // namespace cm::supervise
