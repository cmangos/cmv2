// SPDX-License-Identifier: MIT
// How the password of an account of the page is kept: a salt of its own and a slow key (scrypt), never the password.
//
// Making a key and comparing one take about a tenth of a second and 32 MiB: never on a thread that others wait for.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/crypto/Random.h>
#include <cm/crypto/Scrypt.h>

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace cm::web
{

// The account made with a new database. Its password is known to everybody: until it is changed, the page is for this machine only.
inline constexpr std::string_view default_name = "admin";
inline constexpr std::string_view default_password = "cmangos";

inline constexpr std::size_t min_password = 8;
inline constexpr std::size_t max_password = 128;

struct Password
{
    std::array<std::uint8_t, 16> salt{};
    crypto::ScryptKey key{};
    crypto::ScryptCost cost;

    bool operator==(Password const&) const = default;
};

// What is wrong with a new password; nothing: it is taken. The one of the start is never taken again.
[[nodiscard]] std::optional<std::string_view> password_problem(std::string_view password) noexcept;

[[nodiscard]] cm::expected<Password, crypto::CryptoError> make_password(
    std::string_view password, crypto::RandomSource& random, crypto::ScryptCost const& cost = {}) noexcept;

// Takes the same time whatever the answer.
[[nodiscard]] bool matches(Password const& kept, std::string_view password) noexcept;

} // namespace cm::web
