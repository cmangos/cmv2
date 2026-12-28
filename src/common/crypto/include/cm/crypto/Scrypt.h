// SPDX-License-Identifier: MIT
// scrypt (RFC 7914): a key from a password, slow and hungry for memory on purpose, for whoever would try them all.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/crypto/Error.h>

#include <array>
#include <cstdint>
#include <span>
#include <string_view>

namespace cm::crypto
{

struct ScryptCost
{
    std::uint32_t log_n = 15; // 2^15 blocks of 8 x 128 bytes: 32 MiB for each run
    std::uint32_t r = 8;
    std::uint32_t p = 3;      // three runs, one after the other: about a tenth of a second

    bool operator==(ScryptCost const&) const = default;
};

using ScryptKey = std::array<std::uint8_t, 32>;

// invalid_input for a cost scrypt does not have, or that takes more than 256 MiB.
[[nodiscard]] cm::expected<ScryptKey, CryptoError> scrypt(
    std::string_view password, std::span<const std::uint8_t> salt, ScryptCost const& cost = {}) noexcept;

} // namespace cm::crypto
