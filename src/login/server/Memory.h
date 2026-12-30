// SPDX-License-Identifier: MIT
// What the login reads, held in memory: accounts, their bans, banned addresses, realms.
// Thread safe: the network thread reads them at each login; the login's own changes, the writer's callbacks and the
// control thread change them, each under a short lock (never across the disk).
//
// The service is the only writer of its database: memory is the truth the login reads, the database the durable truth.
// Who changes what, and when memory follows:
//
//   the login itself (network thread)   wrong-password counter, automatic ban: memory at once (the ban is "pending"),
//                                       then a job of the writer; when it is durable the ban becomes an ordinary
//                                       one; if its write fails, the ban is dropped from memory as well (memory =
//                                       disk). The counter lives in memory; the database keeps a copy (its value).
//   administration                     the write first, on the writer's connection; once durable, memory takes the
//                                       new rows of what it touched (db/Image.h, apply()). Callbacks run in commit
//                                       order, so memory follows the database in the same order.
//
// While the writer is degraded, its jobs wait in its queue and are run again: memory is ahead of the disk until it
// is back; nothing the login decided is lost unless the process stops before (it then restarts from the disk).
#pragma once

#include "login/db/Image.h"
#include "login/db/Accounts.h"
#include "login/protocol/Sources.h"
#include "rules/Database.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace cm::login
{

class AccountMemory final : public AccountSource
{
public:
    // Replaces everything (at start).
    void load(std::vector<db::AccountImage> accounts, std::vector<db::IpBanImage> ip_bans);

    [[nodiscard]] cm::expected<std::optional<AccountRecord>, StoreError> find_account(
        std::string_view name, std::int64_t now) override;
    [[nodiscard]] cm::expected<bool, StoreError> is_ip_banned(std::string_view ip, std::int64_t now) override;
    [[nodiscard]] bool use_code(std::uint32_t account_id, std::int64_t step) override;
    [[nodiscard]] std::optional<AccountRecord> find_by_id(std::uint32_t id, std::int64_t now);

    // A wrong password or code: the counters go up (that of the account, that of the address); at the policy's count the address
    // or the account is banned at once (pending until ban_written) and its counter starts again. Account 0: there is none of this
    // name.
    struct WrongPassword
    {
        std::uint32_t failed_logins = 0; // of the account, after this one (0 when it was banned)
        std::uint32_t in_a_row = 0;      // of the account, counting this one (before a ban resets it)
        std::uint32_t from_address = 0;  // from this address, counting this one; 0: not counted
        AppliedEvent::Ban ban = AppliedEvent::Ban::none;
        std::int64_t expires_at = 0; // of the ban
        std::uint64_t pending = 0;   // the ban, for ban_written
    };
    [[nodiscard]] WrongPassword wrong_password(
        std::uint32_t account_id, std::string const& ip, std::int64_t now, WrongPassPolicy const& policy);
    void login_succeeded(std::uint32_t account_id, std::string_view ip);
    // The write of a pending ban is over: durable (it stays), or failed (it goes).
    void ban_written(std::uint64_t pending, bool durable);

    // The new rows of what a durable write touched.
    void apply(db::ImageChanges const& changes);
    // Forgets the bans that have expired.
    void purge(std::int64_t now);

    [[nodiscard]] std::size_t size() const;
    [[nodiscard]] std::size_t ip_bans() const;
    [[nodiscard]] std::size_t pending_bans() const;
    // Roughly what the accounts take, in bytes.
    [[nodiscard]] std::size_t bytes() const;
    [[nodiscard]] std::uint32_t failed_logins(std::uint32_t account_id) const;

private:
    struct PendingBan
    {
        std::uint64_t id = 0;
        AppliedEvent::Ban target = AppliedEvent::Ban::none;
        std::uint32_t account_id = 0;
        std::string ip;
        std::int64_t expires_at = 0;
    };

    struct Try // a wrong password
    {
        std::uint32_t account_id = 0;
        std::int64_t forgotten_at = 0;
    };

    void put(db::AccountImage image); // under the lock
    void erase(std::uint32_t id);     // under the lock
    void merge_ip_ban(std::string const& ip, std::optional<std::int64_t> expires_at); // never shortens

    mutable std::mutex m_mutex;
    std::map<std::string, AccountRecord, std::less<>> m_accounts; // by name (upper case)
    std::unordered_map<std::uint32_t, std::string> m_names;       // id → name
    std::unordered_map<std::uint32_t, std::uint32_t> m_failed;    // id → wrong passwords in a row
    std::map<std::string, std::optional<std::int64_t>, std::less<>> m_ip_bans; // durable; nothing: permanent
    UsedCodes m_codes;
    std::map<std::string, std::vector<Try>, std::less<>> m_tries; // by range (db::banned_range)
    std::vector<PendingBan> m_pending;
    std::uint64_t m_next_pending = 1;
};

class RealmMemory final : public RealmSource
{
public:
    // The realms as stored: at start, and after a write that touched one.
    void set(std::vector<RealmEntry> realms);

    [[nodiscard]] std::vector<RealmEntry> realms() const override;
    // The characters are the store's: 0 until it tells their numbers.
    [[nodiscard]] std::uint8_t character_count(std::uint32_t account_id, std::uint32_t realm_id) const override;

    // From now on, a realm is shown online only when the store has its data ready: the realms of `ready`, none at first.
    void set_ready(std::set<std::uint8_t> ready);
    // The same of its door: only those a relay opened.
    void set_doors(std::set<std::uint8_t> doors);
    // How many play on a realm: its load, and whether it is full.
    void set_players(std::uint8_t realm, std::uint32_t players);
    [[nodiscard]] std::uint32_t players(std::uint8_t realm) const;
    // How many characters an account has on a realm. `all`: what was told before is forgotten.
    struct Count
    {
        std::uint32_t account = 0;
        std::uint8_t realm = 0;
        std::uint8_t count = 0;
    };
    void set_counts(std::span<Count const> counts, bool all);
    // The same over all the realms; nothing while it is not known of each.
    [[nodiscard]] std::optional<std::uint32_t> characters(std::uint32_t account) const;

private:
    mutable std::mutex m_mutex;
    std::optional<std::set<std::uint8_t>> m_ready; // nothing: there is no store to ask
    std::optional<std::set<std::uint8_t>> m_doors; // nothing: there is no relay to wait for
    std::map<std::uint32_t, std::uint32_t> m_players; // by realm
    bool m_counted = false;
    std::unordered_map<std::uint64_t, std::uint8_t> m_counts; // by account and realm; none is 0
    std::shared_ptr<const std::vector<RealmEntry>> m_realms = std::make_shared<const std::vector<RealmEntry>>();
};

// What is changed of the rules of the game, as stored: at start, and after a write that changed any. From any thread.
class RuleMemory
{
public:
    using Changes = std::vector<rules::Change>;
    void set(Changes changes)
    {
        auto now = std::make_shared<Changes const>(std::move(changes));
        std::lock_guard const lock{m_mutex};
        m_changes = std::move(now);
    }
    // Another one each time they change.
    [[nodiscard]] std::shared_ptr<Changes const> changes() const
    {
        std::lock_guard const lock{m_mutex};
        return m_changes;
    }

private:
    mutable std::mutex m_mutex;
    std::shared_ptr<Changes const> m_changes = std::make_shared<Changes const>();
};

} // namespace cm::login
