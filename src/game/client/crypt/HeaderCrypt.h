// SPDX-License-Identifier: MIT
// The encryption of the world connection's headers: one variant per version, behind one interface. Once the client sent
// CMSG_AUTH_SESSION (itself in clear), every header in both directions is encrypted with a key drawn from the session key
// K (40 bytes, as its login made it); the bodies never are.
//
//   classic (1.12.1)  K itself; byte by byte: c = (key[i] ^ p) + last, last = c, i = (i + 1) % 40
//   tbc (2.4.3)       the same steps with key = HMAC-SHA1(a fixed seed of the client, K), 20 bytes
//   wotlk (3.3.5a)    RC4, one stream per direction, each keyed by HMAC-SHA1(a fixed seed per direction, K), the
//                     first 1 024 bytes of each stream dropped
//
// The variant is chosen once, when the crypt is made (the process's version): encrypt and decrypt then test nothing.
// The bytes are encrypted and decrypted in order, as they go: one call per header, or byte by byte.
#pragma once

#include <cm/bytes/Expected.h>

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace cm::client
{

// Which end of the connection holds the crypt: the server, or a test's client.
enum class CryptSide : std::uint8_t
{
    server,
    client,
};

class HeaderCrypt
{
public:
    // The crypt of the process's version for this session key (40 bytes for the current families).
    [[nodiscard]] static cm::expected<HeaderCrypt, std::string> make(std::span<const std::uint8_t> session_key,
                                                                    CryptSide side = CryptSide::server);

    // What this side sends: encrypted in place.
    void encrypt(std::span<std::uint8_t> bytes) noexcept;
    // What this side receives: decrypted in place.
    void decrypt(std::span<std::uint8_t> bytes) noexcept;

private:
    enum class Kind : std::uint8_t
    {
        xor_add, // classic, tbc
        rc4,     // wotlk
    };

    struct Rc4
    {
        std::array<std::uint8_t, 256> s{};
        std::uint8_t i = 0;
        std::uint8_t j = 0;

        void init(std::span<const std::uint8_t> key) noexcept;
        void apply(std::span<std::uint8_t> bytes) noexcept;
    };

    HeaderCrypt() = default;

    Kind m_kind = Kind::xor_add;
    // xor_add: one key for both directions, an index and the last byte per direction.
    std::vector<std::uint8_t> m_key;
    std::size_t m_send_i = 0;
    std::uint8_t m_send_last = 0;
    std::size_t m_recv_i = 0;
    std::uint8_t m_recv_last = 0;
    // rc4: one stream per direction.
    Rc4 m_send;
    Rc4 m_recv;
};

} // namespace cm::client
