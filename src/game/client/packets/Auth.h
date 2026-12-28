// SPDX-License-Identifier: MIT
// The world connection's handshake: SMSG_AUTH_CHALLENGE (the server's seed), CMSG_AUTH_SESSION (the client's build,
// account and proof), SMSG_AUTH_RESPONSE (the verdict, the queue). Each reader is bounded: it fails on a
// short or overlong field, never reads past the body.
//
//   SMSG_AUTH_CHALLENGE   u32 the server's seed; 3.3.5a: before it u32 the zero bits of a proof of work the client does (1:
//                         none to speak of; never above 160, it would never end), after it 32 bytes of seeds
//   CMSG_AUTH_SESSION     u32 build, u32 0, cstring account, [3.3.5a: u32 0], u32 the client's seed, [3.3.5a: u32 region, u32
//                         battlegroup, u32 realm (its number in the list of realms), u64 the proof of work], the digest, then
//                         its AddOns (Addons.h). In clear: the headers are encrypted from the next packet on, both ways
//   SMSG_AUTH_RESPONSE    u8 code; for AUTH_OK and AUTH_WAIT_QUEUE, [u32 0, u8 0, u32 0: the billing; since 2.4.3 u8 the
//                         expansion]; AUTH_WAIT_QUEUE: u32 its place in the queue, 3.3.5a: u8 0. The client keeps the
//                         expansion it had when it is not told: without it, an account is one of the first game
#pragma once

#include "game/client/tables/gen/Tables.h"

#include <cm/bytes/Expected.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace cm::client
{

inline constexpr std::size_t max_account_name = 16; // as the login takes them
inline constexpr std::size_t max_addon_block = std::size_t{8} * 1024; // the client's AddOn list (zlib), kept opaque
inline constexpr std::size_t session_digest_size = 20;

// SMSG_AUTH_CHALLENGE.
struct AuthChallenge
{
    std::uint32_t server_seed = 0;
    std::array<std::uint8_t, 32> seeds{}; // since wotlk: two 16-byte seeds the client does not use for its proof
};

[[nodiscard]] std::vector<std::uint8_t> write(AuthChallenge const& challenge);
[[nodiscard]] cm::expected<AuthChallenge, std::string> read_auth_challenge(std::span<const std::uint8_t> body);

// CMSG_AUTH_SESSION.
struct AuthSession
{
    std::uint32_t build = 0;
    std::uint32_t login_server = 0;
    std::string account; // upper case, as the client logged in
    std::uint32_t client_seed = 0;
    std::array<std::uint8_t, session_digest_size> digest{}; // SHA-1(account, 4 zero bytes, client seed, server seed, K)
    std::vector<std::uint8_t> addons;                       // the AddOn block, as sent (size and zlib), not read
};

[[nodiscard]] cm::expected<AuthSession, std::string> read_auth_session(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write(AuthSession const& session);

// The client's proof as the login service checks it (cm::login::check_session_proof): client seed (4, little endian), server
// seed (4), digest (20).
[[nodiscard]] std::vector<std::uint8_t> session_proof(AuthSession const& session, std::uint32_t server_seed);

// SMSG_AUTH_RESPONSE. The full form (the first answer of a session, `ok` or queued) carries the billing fields and,
// since tbc, the account's expansion; a later queue update carries the position only, and an admission AUTH_OK only.
struct AuthResponse
{
    ResponseCode code = ResponseCode::AUTH_OK;
    bool full = false;
    std::uint8_t expansion = 0;     // full form, since tbc: 0 classic, 1 tbc, 2 wotlk
    std::uint32_t queue_position = 0; // AUTH_WAIT_QUEUE
};

[[nodiscard]] cm::expected<std::vector<std::uint8_t>, std::string> write(AuthResponse const& response);
[[nodiscard]] cm::expected<AuthResponse, std::string> read_auth_response(std::span<const std::uint8_t> body);

} // namespace cm::client
