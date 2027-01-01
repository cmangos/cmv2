// SPDX-License-Identifier: MIT
// A database of the login service filled for the tests: accounts of every kind, realms of every expansion, test settings.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/crypto/Random.h>
#include <cm/store/Database.h>
#include <cm/test/Server.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace cm::login::test
{

inline constexpr std::int64_t data_epoch = 1'800'000'000;
inline constexpr char const* data_totp_secret = "JBSWY3DPEHPK3PXP";

// Accounts (password = name in lower case).
inline constexpr std::uint32_t player_id = 1;       // PLAYER, GM level 0
inline constexpr std::uint32_t gm_id = 2;           // GM, level 2
inline constexpr std::uint32_t administrator_id = 3; // ADMINISTRATOR, level 3
inline constexpr std::uint32_t totp_id = 4;         // TOTP, with an authenticator (data_totp_secret)
inline constexpr std::uint32_t banned_id = 5;       // BANNED, banned for ever
inline constexpr std::uint32_t suspended_id = 6;    // SUSPENDED, banned until data_epoch + 10 years
inline constexpr std::uint32_t locked_id = 7;       // LOCKED, to 10.9.8.7
inline constexpr std::uint32_t brute_id = 8;        // BRUTE, for the automatic ban
inline constexpr std::uint32_t reset_id = 9;        // RESET, for a password change

// Realms: 1 Orchard (tbc, online, PvP), 2 Ashwood (classic, online, port 8086), 3 Northgate (wotlk, offline),
// 4 GM Island (tbc, online, GM level 2 and up).
inline constexpr std::uint32_t orchard_id = 1;
inline constexpr std::uint32_t ashwood_id = 2;
inline constexpr std::uint32_t northgate_id = 3;
inline constexpr std::uint32_t gm_island_id = 4;

struct NewAccount
{
    std::optional<std::uint32_t> id; // imposed, or the next one
    std::string_view name;           // stored upper case
    std::string_view password;
    std::uint8_t gm_level = 0;
    std::string_view totp_secret;
    bool locked = false;
    std::string_view locked_ip;
};

// Inserts an account with a fresh salt and the password's verifier. Returns its id.
[[nodiscard]] cm::expected<std::uint32_t, store::Error> insert_account(
    store::Database& db, NewAccount const& account, crypto::RandomSource& random, std::int64_t now = data_epoch);

// The accounts and realms above, in a migrated database.
[[nodiscard]] cm::expected<void, store::Error> fill_accounts_and_realms(store::Database& db);

// Settings for a test server: 127.0.0.1:<port>, short step timeout, WrongPass at 3 (account bans).
[[nodiscard]] cm::expected<void, store::Error> set_test_settings(store::Database& db, std::uint16_t port);

// The engine of this run of the tests: SQLite, or CM_TEST_ENGINE ("mysql", "postgresql": with the server of cm/test/Server.h;
// without one, the program ends at once, skipped).
[[nodiscard]] store::Engine test_engine();

// An empty database of that engine: in memory, or on its server, dropped at the end.
class TestDatabase
{
public:
    explicit TestDatabase(bool migrated = true);

    [[nodiscard]] store::Database& operator*() noexcept { return m_db; }
    [[nodiscard]] store::Database* operator->() noexcept { return &m_db; }

private:
    // Of a server, one of these; it outlives the connection.
    std::unique_ptr<cm::test::ServerDatabase> m_empty;
    std::unique_ptr<cm::test::PreparedDatabase> m_prepared;
    store::Database m_db;
};

} // namespace cm::login::test
