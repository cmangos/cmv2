// SPDX-License-Identifier: MIT
// Data about the original clients: the strict version check and the realm categories.
//
// *** DATA TO FILL *** The fingerprints are to be computed from our own clients' files, by a tool still to write. Until
// then the strict version check accepts a build and OS that have no fingerprint (it only rejects a known mismatch).
#pragma once

#include <cm/crypto/Sha1.h>

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace cm::login
{

// Sent in every challenge. The client hashes its own files keyed with these bytes and proves the result in
// `version_proof` (SHA1(A | fingerprint)). Any value works; the fingerprints below must be computed with this one.
inline constexpr std::array<std::uint8_t, 16> version_challenge{
    0x50, 0x9A, 0xBC, 0xFE, 0x3C, 0x1B, 0xBD, 0x8D, 0x7C, 0xAD, 0x34, 0x84, 0x77, 0x01, 0x01, 0x34};

// The fingerprint of an unmodified client: its files hashed with `version_challenge`.
struct ClientFingerprint
{
    std::uint16_t build = 0;
    std::string_view os; // as the client reports it: "Win", "OSX"
    crypto::Sha1Digest digest{};
};

// DATA TO FILL: empty for now.
[[nodiscard]] std::span<const ClientFingerprint> client_fingerprints() noexcept;
[[nodiscard]] std::optional<crypto::Sha1Digest> find_fingerprint(std::uint16_t build, std::string_view os) noexcept;

// The category (the tab of the client's realm list, a row of its Cfg_Categories.dbc) of a realm of this time zone. The
// client does not show a realm whose category it does not know:
//   2.4.3, 3.3.5a  the time zone itself, 1 to 30 and 1 to 37; anything else is shown in category 1
//   1.12           always 1: its categories depend on the region set in the client, 1 is the only one they all have
[[nodiscard]] std::uint8_t realm_category(std::uint16_t build, std::uint8_t timezone) noexcept;

} // namespace cm::login
