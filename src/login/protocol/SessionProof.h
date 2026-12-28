// SPDX-License-Identifier: MIT
// The game session's proof: how a client that enters the world shows that it has logged in. The relay passes it on without
// reading it, the login service checks it.
//
// The current families (classic-1.12.1, tbc-2.4.3, wotlk-3.3.5 and their other builds) all prove the session the same
// way: the client sends its own seed and the digest SHA-1(account name, 4 zero bytes, client seed, server seed, K),
// K being the 40-byte session key of its login (little-endian, as SRP6 made it). The proof record is client seed
// (4 bytes), server seed (4 bytes), digest (20 bytes), the seeds as the client sent and the relay drew them.
#pragma once

#include <cm/crypto/Srp6.h>

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cm::login
{

inline constexpr std::size_t session_proof_size = 28;

// The client family of a build: "classic-1.12.1", "tbc-2.4.3", "wotlk-3.3.5"...; nothing for a build not accepted.
[[nodiscard]] std::optional<std::string> client_family_of(std::uint16_t build);

// True when the family's front end knows how to check its proof (the current families).
[[nodiscard]] bool knows_family(std::string_view family) noexcept;

// Checks a proof of `family` for `account` (the name exactly as the client sent it, "#US" included) against the session key of its login.
[[nodiscard]] bool check_session_proof(std::string_view family, std::string_view account,
    crypto::srp6::SessionKey const& key, std::span<const std::uint8_t> proof);

// The proof a client of the current families gives (for the fakes and the tests).
[[nodiscard]] std::vector<std::uint8_t> make_session_proof(std::string_view account,
    crypto::srp6::SessionKey const& key, std::uint32_t client_seed, std::uint32_t server_seed);

} // namespace cm::login
