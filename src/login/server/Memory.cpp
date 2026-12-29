// SPDX-License-Identifier: MIT
#include "login/server/Memory.h"

#include "login/db/Database.h"
#include "login/protocol/RealmList.h"

#include <algorithm>

namespace cm::login
{

namespace
{

bool in_force(std::optional<std::int64_t> expires_at, std::int64_t now) noexcept
{
    return !expires_at || *expires_at > now;
}

// How long a wrong password counts against its address: the time of a ban, within these.
constexpr std::chrono::seconds shortest_memory{600};
constexpr std::chrono::seconds longest_memory{86400};

bool is_loopback(std::string_view ip) noexcept
{
    return ip == "::1" || ip.starts_with("127.");
}

std::size_t heap_of(std::string const& text) noexcept
{
    // Short strings live inside the object.
    return text.capacity() > 15 ? text.capacity() + 1 : 0;
}

} // namespace

// --- Accounts ---------------------------------------------------------------------------------------------------

void AccountMemory::load(std::vector<db::AccountImage> accounts, std::vector<db::IpBanImage> ip_bans)
{
    std::lock_guard const lock{m_mutex};
    m_accounts.clear();
    m_names.clear();
    m_failed.clear();
    m_ip_bans.clear();
    m_pending.clear();
    m_tries.clear();
    m_codes.clear();
    m_names.reserve(accounts.size());
    for (auto& account : accounts)
        put(std::move(account));
    for (auto& ban : ip_bans)
        m_ip_bans.insert_or_assign(std::move(ban.ip), ban.expires_at);
}

void AccountMemory::put(db::AccountImage image)
{
    auto const id = image.record.id;
    if (auto const known = m_names.find(id); known != m_names.end() && known->second != image.record.name)
        m_accounts.erase(known->second); // renamed
    m_names.insert_or_assign(id, image.record.name);
    // The stored counter: a write that resets it (new password, ban lifted) resets it here too.
    m_failed.insert_or_assign(id, image.failed_logins);
    auto name = image.record.name;
    if (auto const known = m_accounts.find(name); known != m_accounts.end() && known->second.totp_secret != image.record.totp_secret)
        m_codes.forget(id); // of another authenticator
    m_accounts.insert_or_assign(std::move(name), std::move(image.record));
}

void AccountMemory::erase(std::uint32_t id)
{
    if (auto const known = m_names.find(id); known != m_names.end())
    {
        m_accounts.erase(known->second);
        m_names.erase(known);
    }
    m_failed.erase(id);
    m_codes.forget(id);
    std::erase_if(m_pending, [id](PendingBan const& ban) {
        return ban.target == AppliedEvent::Ban::account && ban.account_id == id;
    });
}

cm::expected<std::optional<AccountRecord>, StoreError> AccountMemory::find_account(
    std::string_view name, std::int64_t now)
{
    std::lock_guard const lock{m_mutex};
    auto const it = m_accounts.find(name);
    if (it == m_accounts.end())
        return std::optional<AccountRecord>{};
    auto account = it->second;
    std::erase_if(account.bans, [now](AccountBan const& ban) { return !in_force(ban.expires_at, now); });
    for (auto const& pending : m_pending)
    {
        if (pending.target == AppliedEvent::Ban::account && pending.account_id == account.id && pending.expires_at > now)
            account.bans.push_back(AccountBan{pending.expires_at});
    }
    return std::optional<AccountRecord>{std::move(account)};
}

std::optional<AccountRecord> AccountMemory::find_by_id(std::uint32_t id, std::int64_t now)
{
    std::string name;
    {
        std::lock_guard const lock{m_mutex};
        auto const known = m_names.find(id);
        if (known == m_names.end())
            return std::nullopt;
        name = known->second;
    }
    auto account = find_account(name, now);
    return account ? std::move(*account) : std::nullopt;
}

cm::expected<bool, StoreError> AccountMemory::is_ip_banned(std::string_view ip, std::int64_t now)
{
    auto const range = db::banned_range(ip);
    std::lock_guard const lock{m_mutex};
    // The address alone too: an IPv6 one banned before its whole range was.
    for (auto const text : {std::string_view{range}, ip})
        if (auto const it = m_ip_bans.find(text); it != m_ip_bans.end() && in_force(it->second, now))
            return true;
    return std::ranges::any_of(m_pending, [&](PendingBan const& ban) {
        return ban.target == AppliedEvent::Ban::ip && ban.ip == range && ban.expires_at > now;
    });
}

bool AccountMemory::use_code(std::uint32_t account_id, std::int64_t step)
{
    std::lock_guard const lock{m_mutex};
    return m_codes.use(account_id, step);
}

AccountMemory::WrongPassword AccountMemory::wrong_password(
    std::uint32_t account_id, std::string const& ip, std::int64_t now, WrongPassPolicy const& policy)
{
    auto const range = db::banned_range(ip);
    std::lock_guard const lock{m_mutex};
    WrongPassword out;
    if (account_id != 0)
        out.failed_logins = out.in_a_row = ++m_failed[account_id];
    if (policy.max_count == 0)
        return out;
    if (policy.target == WrongPassPolicy::Target::account)
    {
        if (account_id == 0 || out.in_a_row < policy.max_count)
            return out;
        out.failed_logins = 0;
        m_failed[account_id] = 0;
        out.ban = AppliedEvent::Ban::account;
    }
    else
    {
        if (policy.exempt_loopback && is_loopback(range))
            return out;
        // As long as a ban lasts: who waits between two tries does not get more of them than who is banned.
        auto const remembered = std::clamp(policy.ban_time, shortest_memory, longest_memory);
        auto& tries = m_tries[range];
        std::erase_if(tries, [now](Try const& one) { return one.forgotten_at <= now; });
        tries.push_back({account_id, now + remembered.count()});
        out.from_address = static_cast<std::uint32_t>(tries.size());
        if (out.from_address < policy.max_count)
            return out;
        m_tries.erase(range);
        out.ban = AppliedEvent::Ban::ip;
    }
    out.expires_at = now + policy.ban_time.count();
    out.pending = m_next_pending++;
    m_pending.push_back(PendingBan{out.pending, out.ban, account_id, range, out.expires_at});
    return out;
}

void AccountMemory::login_succeeded(std::uint32_t account_id, std::string_view ip)
{
    auto const range = db::banned_range(ip);
    std::lock_guard const lock{m_mutex};
    if (auto const it = m_failed.find(account_id); it != m_failed.end())
        it->second = 0;
    if (auto const it = m_tries.find(range); it != m_tries.end())
    {
        std::erase_if(it->second, [account_id](Try const& one) { return one.account_id == account_id; });
        if (it->second.empty())
            m_tries.erase(it);
    }
}

void AccountMemory::merge_ip_ban(std::string const& ip, std::optional<std::int64_t> expires_at)
{
    auto const [it, added] = m_ip_bans.try_emplace(ip, expires_at);
    if (added)
        return;
    // As the database does: a ban in place is never shortened (a longer one, or a permanent one, stays).
    auto& now = it->second;
    if (now && (!expires_at || *now < *expires_at))
        now = expires_at;
}

void AccountMemory::ban_written(std::uint64_t pending, bool durable)
{
    std::lock_guard const lock{m_mutex};
    auto const it = std::ranges::find(m_pending, pending, &PendingBan::id);
    if (it == m_pending.end())
        return;
    auto ban = std::move(*it);
    m_pending.erase(it);
    if (!durable)
        return; // memory = disk: the ban was not written
    if (ban.target == AppliedEvent::Ban::ip)
        merge_ip_ban(ban.ip, ban.expires_at);
    else if (auto const known = m_names.find(ban.account_id); known != m_names.end())
    {
        if (auto const account = m_accounts.find(known->second); account != m_accounts.end())
            account->second.bans.push_back(AccountBan{ban.expires_at});
    }
}

void AccountMemory::apply(db::ImageChanges const& changes)
{
    std::lock_guard const lock{m_mutex};
    for (auto const& [id, image] : changes.accounts)
    {
        if (image)
            put(*image);
        else
            erase(id);
    }
    for (auto const& [ip, ban] : changes.ip_bans)
    {
        if (ban)
            m_ip_bans.insert_or_assign(ip, ban->expires_at);
        else
            m_ip_bans.erase(ip);
    }
}

void AccountMemory::purge(std::int64_t now)
{
    std::lock_guard const lock{m_mutex};
    std::erase_if(m_ip_bans, [now](auto const& item) { return !in_force(item.second, now); });
    std::erase_if(m_pending, [now](PendingBan const& ban) { return ban.expires_at <= now; });
    std::erase_if(m_tries, [now](auto& item) {
        std::erase_if(item.second, [now](Try const& one) { return one.forgotten_at <= now; });
        return item.second.empty();
    });
    for (auto& [name, account] : m_accounts)
        std::erase_if(account.bans, [now](AccountBan const& ban) { return !in_force(ban.expires_at, now); });
}

std::size_t AccountMemory::size() const
{
    std::lock_guard const lock{m_mutex};
    return m_accounts.size();
}

std::size_t AccountMemory::ip_bans() const
{
    std::lock_guard const lock{m_mutex};
    return m_ip_bans.size();
}

std::size_t AccountMemory::pending_bans() const
{
    std::lock_guard const lock{m_mutex};
    return m_pending.size();
}

std::size_t AccountMemory::bytes() const
{
    // A map node: three pointers and a colour; an unordered node: a pointer and a hash; plus the buckets.
    constexpr std::size_t map_node = 4 * sizeof(void*);
    constexpr std::size_t hash_node = 3 * sizeof(void*);
    std::lock_guard const lock{m_mutex};
    std::size_t total = 0;
    for (auto const& [name, account] : m_accounts)
    {
        total += map_node + sizeof(std::string) + heap_of(name) + sizeof(AccountRecord) + heap_of(account.name) +
                 heap_of(account.locked_ip) + heap_of(account.totp_secret) + account.bans.capacity() * sizeof(AccountBan);
    }
    total += m_names.size() * (hash_node + sizeof(std::uint32_t) + sizeof(std::string)) +
             m_names.bucket_count() * sizeof(void*);
    for (auto const& [id, name] : m_names)
        total += heap_of(name);
    total += m_failed.size() * (hash_node + 2 * sizeof(std::uint32_t)) + m_failed.bucket_count() * sizeof(void*);
    return total;
}

std::uint32_t AccountMemory::failed_logins(std::uint32_t account_id) const
{
    std::lock_guard const lock{m_mutex};
    auto const it = m_failed.find(account_id);
    return it == m_failed.end() ? 0 : it->second;
}

// --- Realms -----------------------------------------------------------------------------------------------------

void RealmMemory::set(std::vector<RealmEntry> realms)
{
    auto now = std::make_shared<const std::vector<RealmEntry>>(std::move(realms));
    std::lock_guard const lock{m_mutex};
    m_realms = std::move(now);
}

std::vector<RealmEntry> RealmMemory::realms() const
{
    std::shared_ptr<const std::vector<RealmEntry>> now;
    std::optional<std::set<std::uint8_t>> ready;
    std::optional<std::set<std::uint8_t>> doors;
    std::map<std::uint32_t, std::uint32_t> players;
    {
        std::lock_guard const lock{m_mutex};
        now = m_realms;
        ready = m_ready;
        doors = m_doors;
        players = m_players;
    }
    auto out = *now;
    for (auto& realm : out)
    {
        if (ready)
            realm.online = realm.online && ready->contains(static_cast<std::uint8_t>(realm.id));
        if (doors)
            realm.online = realm.online && doors->contains(static_cast<std::uint8_t>(realm.id));
        if (auto const in_game = players.find(realm.id); in_game != players.end())
            realm.players = in_game->second;
        show_load(realm);
    }
    return out;
}

namespace
{
std::uint64_t key_of(std::uint32_t account, std::uint32_t realm) noexcept
{
    return (std::uint64_t{account} << 8U) | (realm & 0xFFU);
}
} // namespace

std::uint8_t RealmMemory::character_count(std::uint32_t account_id, std::uint32_t realm_id) const
{
    std::lock_guard const lock{m_mutex};
    auto const found = m_counts.find(key_of(account_id, realm_id));
    return found == m_counts.end() ? std::uint8_t{0} : found->second;
}

std::optional<std::uint32_t> RealmMemory::characters(std::uint32_t account) const
{
    std::lock_guard const lock{m_mutex};
    if (!m_counted || (m_ready && !std::ranges::all_of(*m_realms, [this](RealmEntry const& one) { return m_ready->contains(static_cast<std::uint8_t>(one.id)); })))
        return std::nullopt;
    std::uint32_t out = 0;
    for (std::uint32_t realm = 0; realm <= 0xFF; ++realm) // the store counts those of a realm that was deleted here too
        if (auto const found = m_counts.find(key_of(account, realm)); found != m_counts.end())
            out += found->second;
    return out;
}

void RealmMemory::set_ready(std::set<std::uint8_t> ready)
{
    std::lock_guard const lock{m_mutex};
    m_ready = std::move(ready);
}

void RealmMemory::set_doors(std::set<std::uint8_t> doors)
{
    std::lock_guard const lock{m_mutex};
    m_doors = std::move(doors);
}

void RealmMemory::set_players(std::uint8_t realm, std::uint32_t players)
{
    std::lock_guard const lock{m_mutex};
    m_players.insert_or_assign(realm, players);
}

std::uint32_t RealmMemory::players(std::uint8_t realm) const
{
    std::lock_guard const lock{m_mutex};
    auto const there = m_players.find(realm);
    return there == m_players.end() ? 0 : there->second;
}

void RealmMemory::set_counts(std::span<Count const> counts, bool all)
{
    std::lock_guard const lock{m_mutex};
    m_counted = true;
    if (all)
        m_counts.clear();
    for (auto const& one : counts)
    {
        if (one.count == 0)
            m_counts.erase(key_of(one.account, one.realm));
        else
            m_counts.insert_or_assign(key_of(one.account, one.realm), one.count);
    }
}

} // namespace cm::login
