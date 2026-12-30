// SPDX-License-Identifier: MIT
// The memory image of the login database: what the login reads from memory (accounts, their bans in force,
// banned addresses, realms), read from the database at start, and again for what a tracked write changed.
//
// The service is the only writer of its database: memory is the truth the login reads, the database the durable truth.
// Writes made by the login itself (wrong passwords, automatic bans, the journal) change memory at once and go to the
// writer. Every other write (administration) runs on the writer's connection with change tracking on: the code that
// writes notes the accounts, addresses and realms it touched (note_*); once its batch is committed, memory takes their
// new rows (server/Memory.h).
#pragma once

#include "login/protocol/Sources.h"
#include "rules/Database.h"

#include <cm/bytes/Expected.h>
#include <cm/store/Database.h>
#include <cm/store/Error.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace cm::login::db
{

// An account as memory holds it.
struct AccountImage
{
    AccountRecord record;          // bans: those in force when read
    std::uint32_t failed_logins = 0; // the stored counter of wrong passwords in a row
};

// A banned address: until expires_at (Unix time), or for good.
struct IpBanImage
{
    std::string ip;
    std::optional<std::int64_t> expires_at;
};

// The realms as stored, by id: the address and the online flag are those set by hand.
struct RealmsImage
{
    std::vector<RealmEntry> realms;
};

// Every account, with its bans in force at `now`.
[[nodiscard]] cm::expected<void, store::Error> read_accounts(
    store::Database& db, std::int64_t now, std::function<void(AccountImage)> const& on_account);
// One account by id; nothing when it does not exist.
[[nodiscard]] cm::expected<std::optional<AccountImage>, store::Error> read_account(
    store::Database& db, std::uint32_t id, std::int64_t now);
// The address bans in force at `now`.
[[nodiscard]] cm::expected<std::vector<IpBanImage>, store::Error> read_ip_bans(store::Database& db, std::int64_t now);
// One address: its ban in force, or nothing.
[[nodiscard]] cm::expected<std::optional<IpBanImage>, store::Error> read_ip_ban(
    store::Database& db, std::string const& ip, std::int64_t now);
[[nodiscard]] cm::expected<RealmsImage, store::Error> read_realms(store::Database& db);

// What a tracked write changed, read back on the same connection right after it (inside its job): the new state of
// every account, address and realm it touched.
struct ImageChanges
{
    std::vector<std::pair<std::uint32_t, std::optional<AccountImage>>> accounts; // nothing: deleted
    std::vector<std::pair<std::string, std::optional<IpBanImage>>> ip_bans;      // nothing: no ban in force
    std::optional<RealmsImage> realms;                                           // when a realm changed
    std::optional<std::vector<rules::Change>> rules;                             // when a rule of the game did

    [[nodiscard]] bool empty() const noexcept { return accounts.empty() && ip_bans.empty() && !realms && !rules; }
};

// Change tracking on the writer's thread (the same on every engine: the writers note what they touch, no trigger): on,
// then off with what was noted meanwhile, read back on the same connection.
void begin_tracking() noexcept;
[[nodiscard]] cm::expected<ImageChanges, store::Error> end_tracking(store::Database& db, std::int64_t now);

// Notes, during a tracked write on this thread, a row memory mirrors that it changed (an account with its bans, an
// address's ban, the realms). Outside a tracked write: nothing. Every write of the administration notes what it touches.
void note_account(std::uint32_t id);
void note_ip(std::string const& ip);
void note_realms();
void note_rules();

} // namespace cm::login::db
