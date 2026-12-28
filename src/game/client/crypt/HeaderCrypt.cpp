// SPDX-License-Identifier: MIT
#include "game/client/crypt/HeaderCrypt.h"

#include "game/client/Version.h"

#include <cm/crypto/Hmac.h>

#include <utility>

namespace cm::client
{

namespace
{

// The seeds the clients key their header encryption with (constants of the clients themselves).
constexpr std::array<std::uint8_t, 16> tbc_seed{0x38, 0xA7, 0x83, 0x15, 0xF8, 0x92, 0x25, 0x30,
                                                0x71, 0x98, 0x67, 0xB1, 0x8C, 0x04, 0xE2, 0xAA};
// wotlk: what the server encrypts with (the client decrypts), and what the server decrypts with.
constexpr std::array<std::uint8_t, 16> wotlk_server_send_seed{0xCC, 0x98, 0xAE, 0x04, 0xE8, 0x97, 0xEA, 0xCA,
                                                              0x12, 0xDD, 0xC0, 0x93, 0x42, 0x91, 0x53, 0x57};
constexpr std::array<std::uint8_t, 16> wotlk_server_recv_seed{0xC2, 0xB3, 0x72, 0x3C, 0xC6, 0xAE, 0xD9, 0xB5,
                                                              0x34, 0x3C, 0x53, 0xEE, 0x2F, 0x43, 0x67, 0xCE};
constexpr std::size_t rc4_dropped = 1024;

} // namespace

void HeaderCrypt::Rc4::init(std::span<const std::uint8_t> key) noexcept
{
    for (std::size_t n = 0; n < s.size(); ++n)
        s[n] = static_cast<std::uint8_t>(n);
    std::uint8_t k = 0;
    for (std::size_t n = 0; n < s.size(); ++n)
    {
        k = static_cast<std::uint8_t>(k + s[n] + key[n % key.size()]);
        std::swap(s[n], s[k]);
    }
    i = 0;
    j = 0;
}

void HeaderCrypt::Rc4::apply(std::span<std::uint8_t> bytes) noexcept
{
    for (auto& byte : bytes)
    {
        i = static_cast<std::uint8_t>(i + 1);
        j = static_cast<std::uint8_t>(j + s[i]);
        std::swap(s[i], s[j]);
        byte ^= s[static_cast<std::uint8_t>(s[i] + s[j])];
    }
}

cm::expected<HeaderCrypt, std::string> HeaderCrypt::make(std::span<const std::uint8_t> session_key, CryptSide side)
{
    if (session_key.empty())
        return cm::unexpected(std::string{"header crypt: an empty session key"});
    HeaderCrypt crypt;
    if (since(Expansion::wotlk))
    {
        auto const send_key = crypto::hmac_sha1(wotlk_server_send_seed, session_key);
        auto const recv_key = crypto::hmac_sha1(wotlk_server_recv_seed, session_key);
        if (!send_key || !recv_key)
            return cm::unexpected(std::string{"header crypt: HMAC-SHA1 failed"});
        crypt.m_kind = Kind::rc4;
        // The server sends with the first stream and the client receives with it; the reverse for the second.
        auto const& mine = side == CryptSide::server ? *send_key : *recv_key;
        auto const& theirs = side == CryptSide::server ? *recv_key : *send_key;
        crypt.m_send.init(mine);
        crypt.m_recv.init(theirs);
        std::array<std::uint8_t, rc4_dropped> drop{};
        crypt.m_send.apply(drop);
        drop.fill(0);
        crypt.m_recv.apply(drop);
        return crypt;
    }
    crypt.m_kind = Kind::xor_add;
    if (since(Expansion::tbc))
    {
        auto const key = crypto::hmac_sha1(tbc_seed, session_key);
        if (!key)
            return cm::unexpected(std::string{"header crypt: HMAC-SHA1 failed"});
        crypt.m_key.assign(key->begin(), key->end());
    }
    else
        crypt.m_key.assign(session_key.begin(), session_key.end());
    return crypt;
}

void HeaderCrypt::encrypt(std::span<std::uint8_t> bytes) noexcept
{
    if (m_kind == Kind::rc4)
    {
        m_send.apply(bytes);
        return;
    }
    for (auto& byte : bytes)
    {
        auto const c = static_cast<std::uint8_t>((m_key[m_send_i] ^ byte) + m_send_last);
        m_send_i = (m_send_i + 1) % m_key.size();
        m_send_last = c;
        byte = c;
    }
}

void HeaderCrypt::decrypt(std::span<std::uint8_t> bytes) noexcept
{
    if (m_kind == Kind::rc4)
    {
        m_recv.apply(bytes);
        return;
    }
    for (auto& byte : bytes)
    {
        auto const c = byte;
        byte = static_cast<std::uint8_t>((c - m_recv_last) ^ m_key[m_recv_i]);
        m_recv_i = (m_recv_i + 1) % m_key.size();
        m_recv_last = c;
    }
}

} // namespace cm::client
