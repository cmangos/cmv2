// SPDX-License-Identifier: MIT
#include "login/protocol/MemorySources.h"

#include <cm/crypto/Error.h>
#include <cm/crypto/Srp6.h>

namespace cm::login
{

void MemoryAccounts::add(AccountRecord account)
{
    account.name = crypto::srp6::upper_latin(account.name);
    auto name = account.name;
    m_accounts.insert_or_assign(std::move(name), std::move(account));
}

bool MemoryAccounts::create(std::uint32_t id, std::string_view name, std::string_view password,
    crypto::RandomSource& random, std::uint8_t gm_level)
{
    auto const credentials = crypto::srp6::make_credentials(name, password, random);
    if (!credentials)
        return false;
    AccountRecord account;
    account.id = id;
    account.name = std::string{name};
    account.salt = credentials->salt;
    account.verifier = credentials->verifier;
    account.gm_level = gm_level;
    add(std::move(account));
    return true;
}

AccountRecord* MemoryAccounts::find_by_id(std::uint32_t id)
{
    for (auto& [name, account] : m_accounts)
    {
        if (account.id == id)
            return &account;
    }
    return nullptr;
}

void MemoryAccounts::ban_ip(std::string ip, std::optional<std::int64_t> expires_at)
{
    m_ip_bans.insert_or_assign(std::move(ip), expires_at);
}

void MemoryAccounts::apply(LoginEvent const& event, std::int64_t now, WrongPassPolicy const& policy)
{
    if (auto const* success = std::get_if<LoginSucceeded>(&event))
    {
        m_failed_logins.erase(success->account_id);
        return;
    }
    auto const* wrong = std::get_if<WrongPassword>(&event);
    if (wrong == nullptr)
        return;
    auto const count = ++m_failed_logins[wrong->account_id];
    if (policy.max_count == 0 || count < policy.max_count)
        return;
    auto const expires_at = now + policy.ban_time.count();
    if (policy.target == WrongPassPolicy::Target::ip)
    {
        ban_ip(wrong->ip, expires_at);
    }
    else if (auto* account = find_by_id(wrong->account_id))
    {
        account->bans.push_back(AccountBan{expires_at});
    }
    m_failed_logins.erase(wrong->account_id);
}

std::uint32_t MemoryAccounts::failed_logins(std::uint32_t account_id) const
{
    auto const it = m_failed_logins.find(account_id);
    return it == m_failed_logins.end() ? 0 : it->second;
}

cm::expected<std::optional<AccountRecord>, StoreError> MemoryAccounts::find_account(
    std::string_view name, std::int64_t now)
{
    if (m_unavailable)
        return cm::unexpected(StoreError::unavailable);
    auto const it = m_accounts.find(name);
    if (it == m_accounts.end())
        return std::optional<AccountRecord>{};
    auto account = it->second;
    std::erase_if(account.bans, [now](AccountBan const& ban) { return ban.expires_at && *ban.expires_at <= now; });
    return std::optional<AccountRecord>{std::move(account)};
}

cm::expected<bool, StoreError> MemoryAccounts::is_ip_banned(std::string_view ip, std::int64_t now)
{
    if (m_unavailable)
        return cm::unexpected(StoreError::unavailable);
    auto const it = m_ip_bans.find(ip);
    if (it == m_ip_bans.end())
        return false;
    auto const& expires_at = it->second;
    if (!expires_at)
        return true; // permanent
    return *expires_at > now;
}

void MemoryRealms::add(RealmEntry realm)
{
    m_realms.push_back(std::move(realm));
}

void MemoryRealms::set_characters(std::uint32_t account_id, std::uint32_t realm_id, std::uint8_t count)
{
    m_characters[{account_id, realm_id}] = count;
}

std::uint8_t MemoryRealms::character_count(std::uint32_t account_id, std::uint32_t realm_id) const
{
    auto const it = m_characters.find({account_id, realm_id});
    return it == m_characters.end() ? 0 : it->second;
}

void MemorySessionKeys::put(SessionKeyEntry entry)
{
    auto name = entry.account;
    std::lock_guard const lock{m_mutex};
    m_keys.insert_or_assign(std::move(name), std::move(entry));
}

std::optional<SessionKeyEntry> MemorySessionKeys::find(std::string_view account, std::int64_t now) const
{
    std::lock_guard const lock{m_mutex};
    auto const it = m_keys.find(account);
    if (it == m_keys.end() || it->second.expires_at <= now)
        return std::nullopt;
    return it->second;
}

void MemorySessionKeys::purge(std::int64_t now)
{
    std::lock_guard const lock{m_mutex};
    std::erase_if(m_keys, [now](auto& item) {
        if (item.second.expires_at > now)
            return false;
        crypto::wipe(item.second.key);
        return true;
    });
}

bool MemorySessionKeys::erase(std::string_view account)
{
    std::lock_guard const lock{m_mutex};
    auto const it = m_keys.find(account);
    if (it == m_keys.end())
        return false;
    crypto::wipe(it->second.key);
    m_keys.erase(it);
    return true;
}

} // namespace cm::login

namespace cm::login
{

MemorySessionKeys::MemorySessionKeys(MemorySessionKeys const& other) : SessionKeyStore()
{
    std::lock_guard const lock{other.m_mutex};
    m_keys = other.m_keys;
}

MemorySessionKeys& MemorySessionKeys::operator=(MemorySessionKeys const& other)
{
    if (this == &other)
        return *this;
    std::scoped_lock const lock{m_mutex, other.m_mutex};
    m_keys = other.m_keys;
    return *this;
}

std::size_t MemorySessionKeys::size() const
{
    std::lock_guard const lock{m_mutex};
    return m_keys.size();
}

} // namespace cm::login
