// SPDX-License-Identifier: MIT
#include "web/db/Passwords.h"

#include <cm/crypto/Error.h>

namespace cm::web
{

std::optional<std::string_view> password_problem(std::string_view password) noexcept
{
    if (password == default_password)
        return "everybody knows this one: choose another";
    if (password.size() < min_password)
        return "at least 8 characters";
    if (password.size() > max_password)
        return "at most 128 bytes";
    return std::nullopt;
}

cm::expected<Password, crypto::CryptoError> make_password(
    std::string_view password, crypto::RandomSource& random, crypto::ScryptCost const& cost) noexcept
{
    Password out;
    out.cost = cost;
    if (auto const filled = random.fill(out.salt); !filled)
        return cm::unexpected(filled.error());
    auto const key = crypto::scrypt(password, out.salt, cost);
    if (!key)
        return cm::unexpected(key.error());
    out.key = *key;
    return out;
}

bool matches(Password const& kept, std::string_view password) noexcept
{
    auto const key = crypto::scrypt(password, kept.salt, kept.cost);
    return key && crypto::equal_constant_time(*key, kept.key);
}

} // namespace cm::web
