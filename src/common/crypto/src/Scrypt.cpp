// SPDX-License-Identifier: MIT
#include <cm/crypto/Scrypt.h>

#include <openssl/evp.h>

namespace cm::crypto
{

cm::expected<ScryptKey, CryptoError> scrypt(
    std::string_view password, std::span<const std::uint8_t> salt, ScryptCost const& cost) noexcept
{
    constexpr std::uint64_t most_memory = std::uint64_t{256} << 20U;
    if (cost.log_n < 1 || cost.log_n > 20 || cost.r < 1 || cost.r > 32 || cost.p < 1 || cost.p > 16 ||
        (std::uint64_t{128} * cost.r << cost.log_n) > most_memory)
        return cm::unexpected(CryptoError::invalid_input);
    ScryptKey key{};
    // A little more than the blocks: OpenSSL counts its own buffers too.
    if (EVP_PBE_scrypt(password.data(), password.size(), salt.data(), salt.size(), std::uint64_t{1} << cost.log_n, cost.r, cost.p,
            most_memory + (std::uint64_t{1} << 20U), key.data(), key.size()) != 1)
        return cm::unexpected(CryptoError::library_failure);
    return key;
}

} // namespace cm::crypto
