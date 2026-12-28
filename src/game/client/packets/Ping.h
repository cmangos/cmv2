// SPDX-License-Identifier: MIT
// CMSG_PING (the client's sequence and its last latency, every 30 s) and SMSG_PONG (the sequence back), the same in the
// three versions. CMSG_KEEP_ALIVE (since tbc) has no body and no answer; it may come at any time, before the
// world too.
#pragma once

#include <cm/bytes/Expected.h>

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace cm::client
{

struct Ping
{
    std::uint32_t sequence = 0;
    std::uint32_t latency = 0; // ms, the last measured (0 before the first pong)
};

[[nodiscard]] cm::expected<Ping, std::string> read_ping(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write(Ping const& ping);

// SMSG_PONG: the sequence of the ping it answers.
[[nodiscard]] std::vector<std::uint8_t> write_pong(std::uint32_t sequence);
[[nodiscard]] cm::expected<std::uint32_t, std::string> read_pong(std::span<const std::uint8_t> body);

} // namespace cm::client
