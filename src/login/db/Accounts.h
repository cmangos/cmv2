// SPDX-License-Identifier: MIT
// The login's accounts and realms read straight from the database, and what a login changes in it.
//
// The sources only say "unavailable" to the login state machine; the store's error itself goes to an error sink (the log).
#pragma once

#include "login/protocol/LoginSession.h"
#include "login/protocol/Sources.h"

#include <cm/bytes/Expected.h>
#include <cm/store/Database.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace cm::login
{

using StoreErrorSink = std::function<void(store::Error const&)>;

// What applying a login event did, for the log.
struct AppliedEvent
{
    enum class Ban : std::uint8_t
    {
        none,
        ip,
        account,
    };

    Ban ban = Ban::none;
    std::uint32_t failed_logins = 0; // the account's counter after the event
};

// Who made the automatic bans.
inline constexpr std::string_view automatic_ban_author = "login";

class StoredAccounts final : public AccountSource
{
public:
    explicit StoredAccounts(store::Database& db, StoreErrorSink on_error = {}) noexcept
        : m_db(db), m_on_error(std::move(on_error))
    {
    }

    [[nodiscard]] cm::expected<std::optional<AccountRecord>, StoreError> find_account(
        std::string_view name, std::int64_t now) override;
    [[nodiscard]] cm::expected<bool, StoreError> is_ip_banned(std::string_view ip, std::int64_t now) override;
    [[nodiscard]] bool use_code(std::uint32_t account_id, std::int64_t step) override { return m_codes.use(account_id, step); }

    // Applies what a login event changes, as one unit:
    // - success: db::record_login;
    // - wrong password: the counter goes up; at WrongPassPolicy::max_count the IP or the account is banned for ban_time
    //   (never shortening a longer IP ban) and the counter starts again;
    // - failure: nothing (logs only).
    [[nodiscard]] cm::expected<AppliedEvent, store::Error> apply(
        LoginEvent const& event, std::int64_t now, WrongPassPolicy const& policy);

    // Deletes the IP bans that have expired (account bans stay, as history). Returns how many.
    [[nodiscard]] cm::expected<int, store::Error> purge_expired_ip_bans(std::int64_t now);

private:
    StoreError report(store::Error const& error) const;

    store::Database& m_db;
    UsedCodes m_codes;
    StoreErrorSink m_on_error;
};

class StoredRealms final : public RealmSource
{
public:
    explicit StoredRealms(store::Database& db, StoreErrorSink on_error = {}) noexcept
        : m_db(db), m_on_error(std::move(on_error))
    {
    }

    // Read at each call; on a store error, no realm (and the error goes to the sink).
    [[nodiscard]] std::vector<RealmEntry> realms() const override;
    // 0: the characters are the store's, which will tell their numbers.
    [[nodiscard]] std::uint8_t character_count(std::uint32_t account_id, std::uint32_t realm_id) const override;

private:
    store::Database& m_db;
    StoreErrorSink m_on_error;
};

namespace db
{

// A login that succeeded: the failed-password counter reset, the last locale, OS and platform; a full login (not a reconnect)
// adds a row to the journal. Nothing if the account was deleted meanwhile.
[[nodiscard]] cm::expected<void, store::Error> record_login(
    store::Database& db, LoginSucceeded const& login, std::int64_t now);

} // namespace db

// The client builds a realm serves when it has no row in realm_build: those of its expansion.
[[nodiscard]] std::vector<std::uint16_t> default_builds(std::int64_t expansion);

// "8606 12340" → {8606, 12340}; anything that is not a build number is skipped.
[[nodiscard]] std::vector<std::uint16_t> parse_builds(std::string_view text);

} // namespace cm::login
