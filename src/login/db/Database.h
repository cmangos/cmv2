// SPDX-License-Identifier: MIT
// The login service's database: its tables, and the writes that the login and the administration share.
//
//   setting         the service's settings (Settings.h)
//   secret          bytes made at the first start: the seed of the fake challenges given to unknown accounts
//   account         one row per account. username: ASCII, upper case, as the client sends it for SRP6. The password is never
//                   there: only its salt and its verifier, 32 bytes each, little-endian as on the wire
//                   clients: the ones it may use ("classic tbc"), empty for any
//   account_ban     every ban an account ever had. In force: not lifted, not expired; expires_at NULL: for good
//   ip_ban          the banned addresses, one row each
//   account_logon   one row per full login
//   realm           the realms; the id travels in one byte of the realm list
//   realm_build     the client builds a realm accepts, when they are not the usual ones of its expansion
//   realm_setting   the game settings of a realm, keys in lower case
//
// Dates are Unix seconds (UTC), yes or no is 1 or 0. The ids of the accounts, bans and logons are given by the database and never
// given twice, so that what refers to a deleted account elsewhere (its characters) never becomes another one's. An import that
// brings ids of its own calls store::Database::continue_ids after it.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/crypto/Random.h>
#include <cm/store/Connection.h>
#include <cm/store/Database.h>
#include <cm/store/Error.h>
#include <cm/store/Migrations.h>
#include <cm/store/Settings.h>

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace cm::login::db
{

inline constexpr std::uint32_t application_id = 0x434D4C4F; // "CMLO"

[[nodiscard]] store::Schema schema();

struct Opened
{
    store::Database db;
    store::MigrationReport migration;
};

// Opens the database (made if there is none) and brings it to the latest migration: an existing one is backed up first; a
// newer one is refused (ErrorKind::schema_too_new), so is another program's. `software`: recorded with the migration.
[[nodiscard]] cm::expected<Opened, store::Error> open_database(
    store::Place const& place, std::string_view software, std::int64_t now);

// The same on a database already open.
[[nodiscard]] cm::expected<store::MigrationReport, store::Error> migrate(
    store::Database& db, std::string_view software, std::int64_t now);

// Every setting of the service (Settings.h), checked.
[[nodiscard]] cm::expected<store::Settings, store::Error> load_settings(store::Database& db);

using ServerSecret = std::array<std::uint8_t, 32>;

// The secret behind the fake challenges of unknown accounts: made at first start, then kept, so that an unknown name gets the
// same salt across restarts.
[[nodiscard]] cm::expected<ServerSecret, store::Error> login_secret(
    store::Database& db, crypto::RandomSource& random, std::int64_t now);

// --- In the caller's write transaction ---

// Bans an address. `replace`: the ban takes the place of the address's previous one (an explicit ban); otherwise it never
// shortens one in place. True when written.
[[nodiscard]] cm::expected<bool, store::Error> ban_address(store::Database& db, std::string_view ip,
    std::int64_t created_at, std::optional<std::int64_t> expires_at, std::string_view author, std::string_view reason,
    bool replace);

// A ban of an account; its id.
[[nodiscard]] cm::expected<std::int64_t, store::Error> add_account_ban(store::Database& db, std::int64_t account_id,
    std::int64_t created_at, std::optional<std::int64_t> expires_at, std::string_view author, std::string_view reason);

// A full login, for the journal; its id.
[[nodiscard]] cm::expected<std::int64_t, store::Error> add_logon(
    store::Database& db, std::int64_t account_id, std::string_view ip, std::int64_t logged_at);

// Deletes an account, with its bans and its logons. The one place an account goes away: once the store keeps characters, the
// account will first be marked (AccountRecord::deleting: no login meanwhile), and this will run when the store has answered
// that its characters are gone.
[[nodiscard]] cm::expected<void, store::Error> remove_account(store::Database& db, std::int64_t account_id);

// ASCII letters in lower case: a realm's name as its unique key (realm.name_key), the key of a game setting.
[[nodiscard]] std::string ascii_lower(std::string_view text);

// --- All or nothing ---

namespace detail
{
[[nodiscard]] cm::expected<void, store::Error> begin_part(store::Database& db);
void undo_part(store::Database& db) noexcept;
[[nodiscard]] cm::expected<void, store::Error> end_part(store::Database& db);
} // namespace detail

// Runs `body` (→ cm::expected<T, E>) as one unit, undone when it fails: in its own transaction, or as a part of the one already
// open (a job of the writer runs inside its batch's). `to_error` turns a store::Error into the body's error.
template <class F, class ToError>
auto atomically(store::Database& db, F&& body, ToError&& to_error) -> std::invoke_result_t<F&>
{
    using R = std::invoke_result_t<F&>;
    if (!db.in_transaction())
    {
        auto tx = db.begin();
        if (!tx)
            return R{cm::unexpected(to_error(tx.error()))};
        auto result = std::invoke(body);
        if (!result)
            return result; // undone by the destructor
        if (auto const committed = tx->commit(); !committed)
            return R{cm::unexpected(to_error(committed.error()))};
        return result;
    }
    if (auto const begun = detail::begin_part(db); !begun)
        return R{cm::unexpected(to_error(begun.error()))};
    auto result = std::invoke(body);
    if (!result)
    {
        detail::undo_part(db);
        return result;
    }
    if (auto const ended = detail::end_part(db); !ended)
        return R{cm::unexpected(to_error(ended.error()))};
    return result;
}

// The same for a body whose error is a store::Error.
template <class F>
auto atomically(store::Database& db, F&& body) -> std::invoke_result_t<F&>
{
    return atomically(db, std::forward<F>(body), [](store::Error const& error) { return error; });
}

} // namespace cm::login::db
