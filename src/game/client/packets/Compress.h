// SPDX-License-Identifier: MIT
// SMSG_COMPRESSED_UPDATE_OBJECT (0x1F6 in the three versions): an SMSG_UPDATE_OBJECT whose body is deflated:
//
//   u32 the size of the plain body, then one zlib stream (header 78 01: level 1, a window of 32 KiB) to the packet's end
//
// The official servers sent every update whose body is 96 bytes or more this way, without exception (even the rare one that
// grows), and none below; theirs is zlib's level 1. The client inflates it and reads the plain packet.
//
// The size told must be the true one: 1.12.1's client reads memory it never filled when it is larger.
#pragma once

#include "game/client/tables/gen/Tables.h"

#include <cm/bytes/Expected.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace cm::client
{

// The smallest body of an SMSG_UPDATE_OBJECT that goes compressed.
inline constexpr std::size_t compress_from = 96;
[[nodiscard]] constexpr bool goes_compressed(Opcode opcode, std::size_t body_size) noexcept
{
    return opcode == Opcode::SMSG_UPDATE_OBJECT && body_size >= compress_from;
}

// What a compressor did since its start.
struct CompressCounters
{
    std::uint64_t packets = 0;
    std::uint64_t bytes_in = 0;  // the plain bodies
    std::uint64_t bytes_out = 0; // the bodies of the compressed packets, each counted once
    std::chrono::nanoseconds time{};
    std::chrono::nanoseconds longest{}; // the longest one packet took
};

// Writes the bodies of SMSG_COMPRESSED_UPDATE_OBJECT, one after the other. One zlib state (~260 KiB, made at the first
// packet), reset between two packets and never made again: 2 us for 200 bytes against 15; each packet is a stream of
// its own all the same. Not thread safe.
class UpdateCompressor
{
public:
    UpdateCompressor();
    ~UpdateCompressor();
    UpdateCompressor(UpdateCompressor const&) = delete;
    UpdateCompressor& operator=(UpdateCompressor const&) = delete;

    // The compressed body of a plain one, in the compressor's buffer: valid until the next call.
    [[nodiscard]] cm::expected<std::span<const std::uint8_t>, std::string> compress(std::span<const std::uint8_t> body);
    [[nodiscard]] CompressCounters const& counters() const noexcept { return m_counters; }

private:
    struct State;
    std::unique_ptr<State> m_state;
    std::unique_ptr<std::uint8_t[]> m_buffer; // given back after an exceptional packet
    std::size_t m_capacity = 0;
    CompressCounters m_counters;
};

// The plain body of an SMSG_COMPRESSED_UPDATE_OBJECT, as the client reads it (a test's client). Refused: a size above
// `max_size`, a stream cut short, damaged or not of its size, bytes after it.
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> read_compressed_update(
    std::span<const std::uint8_t> body, std::size_t max_size);

} // namespace cm::client
