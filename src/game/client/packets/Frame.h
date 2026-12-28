// SPDX-License-Identifier: MIT
// The framing of the world connection (the same in the three versions):
//
//   client → server   size (big endian, 2 bytes; 3 when its first byte has 0x80: ((b0 & 0x7F) << 16) | b1 << 8 | b2),
//                     then the opcode (u32, little endian); the size counts the opcode and the body
//   server → client   size (big endian, 2 bytes; 3 for a size above 0x7FFF), then the opcode (u16)
//
// Once the crypt is set (HeaderCrypt.h), every header is encrypted; a body never is. The decoder
// decrypts each header exactly once, in order, as its bytes come; it never reads past what it was given, and refuses
// a size below the opcode's or above its bound.
#pragma once

#include "game/client/crypt/HeaderCrypt.h"
#include "game/client/tables/gen/Tables.h"

#include <cm/bytes/Expected.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace cm::client
{

// Whose packets a decoder reads.
enum class Sender : std::uint8_t
{
    client,
    server,
};

struct Packet
{
    std::uint32_t opcode = 0; // the number of the process's version (find_opcode gives its name)
    std::vector<std::uint8_t> body;
};

struct PacketView
{
    std::uint32_t opcode = 0;
    std::span<const std::uint8_t> body;
};

class Decoder
{
public:
    // `max_body`: the largest body accepted (a larger size is an error: the connection is dropped).
    Decoder(Sender from, std::size_t max_body) noexcept
        : m_from(from), m_max_body(max_body)
    {
    }

    // From the next header on, headers are decrypted with `crypt` (kept by the caller, alive as long as the decoder).
    void set_crypt(HeaderCrypt* crypt) noexcept { m_crypt = crypt; }
    // The bytes received, appended.
    void feed(std::span<const std::uint8_t> bytes);
    // The next whole packet; nothing while more bytes are needed; an error when the stream cannot be valid.
    [[nodiscard]] cm::expected<std::optional<Packet>, std::string> next();
    // The same, its body a view into the decoder's buffer (no copy): valid until the next call to next(), next_view()
    // or feed().
    [[nodiscard]] cm::expected<std::optional<PacketView>, std::string> next_view();
    // Bytes received and not yet read as a packet.
    [[nodiscard]] std::size_t pending() const noexcept { return m_buffer.size() - m_pos; }

private:
    Sender m_from;
    std::size_t m_max_body;
    HeaderCrypt* m_crypt = nullptr;
    std::vector<std::uint8_t> m_buffer;
    std::size_t m_pos = 0;       // the start of the current packet
    std::size_t m_decrypted = 0; // bytes of the current header already decrypted
};

// A packet as the server sends it: its header (encrypted when `crypt` is given) and its body. Fails when the version
// has no such opcode, or the body is too large for a header.
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> server_packet(
    Opcode opcode, std::span<const std::uint8_t> body, HeaderCrypt* crypt);
// A server packet's header alone (its size counts a body of `body_size` bytes), encrypted when `crypt` is given: for
// a body that is elsewhere, sent after it in one gathered write. `size` bytes of `bytes` are used.
struct ServerHeader
{
    std::array<std::uint8_t, 5> bytes{};
    std::uint8_t size = 0;
};
[[nodiscard]] cm::expected<ServerHeader, std::string> server_header(Opcode opcode, std::size_t body_size,
                                                                   HeaderCrypt* crypt);
// A packet as the client sends it (a test's client).
[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> client_packet(
    Opcode opcode, std::span<const std::uint8_t> body, HeaderCrypt* crypt);

} // namespace cm::client
