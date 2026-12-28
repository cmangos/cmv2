// SPDX-License-Identifier: MIT
// The client builds the login server accepts, and the two families of packet layouts.
#pragma once

#include <cstdint>
#include <optional>

namespace cm::login
{

// Packet layouts differ between the 1.12 clients and the later ones (table in Protocol.h). Checked against the clients
// 1.12.1 (5875), 2.4.3 (8606) and 3.3.5a (12340); the other builds are taken to be like their family.
enum class ClientFamily : std::uint8_t
{
    classic, // build <= 6141: 1.12.1, 1.12.2, 1.12.3
    modern,  // later builds: 2.4.3, 3.x
};

inline constexpr std::uint16_t last_classic_build = 6141;
inline constexpr std::uint16_t last_short_failure_build = 6005; // 1.12.2: see encode_proof_failure
inline constexpr std::uint16_t first_authenticator_build = 8606; // the authenticator appeared with 2.4.3

[[nodiscard]] constexpr ClientFamily family_of(std::uint16_t build) noexcept
{
    return build <= last_classic_build ? ClientFamily::classic : ClientFamily::modern;
}

// The version shown to the player for a build ("2.4.3").
struct BuildInfo
{
    std::uint16_t build = 0;
    std::uint8_t major = 0;
    std::uint8_t minor = 0;
    std::uint8_t bugfix = 0;
    char hotfix = ' ';
};

// Accepted: 5875, 6005, 6141, 8606, 9947, 10505, 11159, 11403, 11723, 12340, and every build from 13930 on.
[[nodiscard]] std::optional<BuildInfo> find_accepted_build(std::uint16_t build) noexcept;

} // namespace cm::login
