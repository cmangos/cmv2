// SPDX-License-Identifier: MIT
// In-memory implementations of the sources: for tests, fuzzing, and the realm registry and session keys of
// the login service (which live in memory by design).
#pragma once

#include "login/protocol/LoginSession.h"
#include "login/protocol/Sources.h"

#include <cm/crypto/Random.h>

#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cm::login
{

class MemoryAccounts final : public AccountSource
{
public:
    // Adds or replaces an account (by name, upper case).
    void add(AccountRecord account);
    // Creates an account with a new random salt and the verifier of `password`. False if the crypto failed.
    bool create(std::uint32_t id, std::string_view name, std::string_view password, crypto::RandomSource& random,
        std::uint8_t gm_level = 0);
    [[nodiscard]] AccountRecord* find_by_id(std::uint32_t id);

    void ban_ip(std::string ip, std::optional<std::int64_t> expires_at);
    // The next calls fail with StoreError::unavailable while set.
    void set_unavailable(bool unavailable) noexcept { m_unavailable = unavailable; }

    // Applies what a login event asks of the account store: reset or count failed passwords, ban per the policy.
    void apply(LoginEvent const& event, std::int64_t now, WrongPassPolicy const& policy);
    [[nodiscard]] std::uint32_t failed_logins(std::uint32_t account_id) const;

    [[nodiscard]] cm::expected<std::optional<AccountRecord>, StoreError> find_account(
        std::string_view name, std::int64_t now) override;
    [[nodiscard]] cm::expected<bool, StoreError> is_ip_banned(std::string_view ip, std::int64_t now) override;
    [[nodiscard]] bool use_code(std::uint32_t account_id, std::int64_t step) override { return m_codes.use(account_id, step); }

private:
    std::map<std::string, AccountRecord, std::less<>> m_accounts;
    std::map<std::uint32_t, std::uint32_t> m_failed_logins;
    std::map<std::string, std::optional<std::int64_t>, std::less<>> m_ip_bans;
    UsedCodes m_codes;
    bool m_unavailable = false;
};

class MemoryRealms final : public RealmSource
{
public:
    void add(RealmEntry realm);
    void set_characters(std::uint32_t account_id, std::uint32_t realm_id, std::uint8_t count);

    [[nodiscard]] std::vector<RealmEntry> realms() const override { return m_realms; }
    [[nodiscard]] std::uint8_t character_count(std::uint32_t account_id, std::uint32_t realm_id) const override;

private:
    std::vector<RealmEntry> m_realms;
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint8_t> m_characters;
};

// Thread safe: the login service's login (network thread), link server and administration (control thread) share it.
class MemorySessionKeys final : public SessionKeyStore
{
public:
    MemorySessionKeys() = default;
    // Copies (tests, fuzzing) take the other's lock.
    MemorySessionKeys(MemorySessionKeys const& other);
    MemorySessionKeys& operator=(MemorySessionKeys const& other);
    ~MemorySessionKeys() override = default;

    void put(SessionKeyEntry entry) override;
    [[nodiscard]] std::optional<SessionKeyEntry> find(std::string_view account, std::int64_t now) const override;
    // Forgets expired keys.
    void purge(std::int64_t now);
    // Forgets the account's key (password changed, account deleted): its next connection is a full login.
    bool erase(std::string_view account);
    [[nodiscard]] std::size_t size() const;

private:
    mutable std::mutex m_mutex;
    std::map<std::string, SessionKeyEntry, std::less<>> m_keys;
};

// A clock that moves only when told to.
class ManualClock final : public Clock
{
public:
    explicit ManualClock(std::int64_t now) noexcept : m_now(now) {}
    [[nodiscard]] std::int64_t unix_now() const noexcept override { return m_now; }
    void set(std::int64_t now) noexcept { m_now = now; }
    void advance(std::int64_t seconds) noexcept { m_now += seconds; }

private:
    std::int64_t m_now;
};

} // namespace cm::login
