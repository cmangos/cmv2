// SPDX-License-Identifier: MIT
// The accounts of the page, in the database. Whoever can open the page is one of them; there is always at least one.
#pragma once

#include "web/db/Passwords.h"

#include <cm/bytes/Expected.h>
#include <cm/store/Database.h>
#include <cm/store/Error.h>

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace cm::web
{

inline constexpr std::size_t max_name = 32;

struct Account
{
    std::int64_t id = 0;
    std::string name;
    Password password;
    bool has_default_password = false;
    std::int64_t created_at = 0;
    std::int64_t changed_at = 0; // its password
};

// 1 to 32 letters, digits, '.', '_' or '-'.
[[nodiscard]] bool is_valid_name(std::string_view name) noexcept;
// Names are the same whatever their case.
[[nodiscard]] std::string name_key(std::string_view name);

// One login. Its token is not here, only its fingerprint.
struct Session
{
    std::array<std::uint8_t, 32> key{};
    std::int64_t account = 0;
    std::int64_t opened_at = 0;
    std::int64_t used_at = 0;
};

enum class Refused : std::uint8_t
{
    taken,    // another account has this name
    unknown,  // no such account any more
    last_one, // nobody could open the page
};
// Why a change was not made: a rule, or the database.
using Refusal = std::variant<Refused, store::Error>;

[[nodiscard]] cm::expected<std::vector<Account>, store::Error> read_accounts(store::Database& db);
[[nodiscard]] cm::expected<std::vector<Session>, store::Error> read_sessions(store::Database& db);
[[nodiscard]] cm::expected<void, store::Error> put_session(store::Database& db, Session const& session); // a new one, or its last use
[[nodiscard]] cm::expected<void, store::Error> remove_session(store::Database& db, std::array<std::uint8_t, 32> const& key);
// The id of the new account.
[[nodiscard]] cm::expected<std::int64_t, Refusal> add_account(store::Database& db, Account const& account);
// Its sessions end with the old password.
[[nodiscard]] cm::expected<void, Refusal> set_password(store::Database& db, std::int64_t id, Password const& password, std::int64_t now);
// With its sessions.
[[nodiscard]] cm::expected<void, Refusal> remove_account(store::Database& db, std::int64_t id);

} // namespace cm::web
