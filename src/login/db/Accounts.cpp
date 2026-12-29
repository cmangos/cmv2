// SPDX-License-Identifier: MIT
#include "login/db/Accounts.h"

#include "login/db/Database.h"
#include "login/db/Image.h"

#include <algorithm>
#include <charconv>
#include <format>
#include <variant>

namespace cm::login
{

// --- Accounts -------------------------------------------------------------------------------------------------

StoreError StoredAccounts::report(store::Error const& error) const
{
    if (m_on_error)
        m_on_error(error);
    return StoreError::unavailable;
}

cm::expected<std::optional<AccountRecord>, StoreError> StoredAccounts::find_account(
    std::string_view name, std::int64_t now)
{
    auto const id = m_db.scalar_int64("SELECT account_id FROM account WHERE username = ?", name);
    if (!id)
        return cm::unexpected(report(id.error()));
    if (!id->has_value())
        return std::optional<AccountRecord>{};
    auto image = db::read_account(m_db, static_cast<std::uint32_t>(id->value_or(0)), now);
    if (!image)
        return cm::unexpected(report(image.error()));
    auto& found = *image;
    if (!found)
        return std::optional<AccountRecord>{};
    return std::optional<AccountRecord>{std::move(found->record)};
}

cm::expected<bool, StoreError> StoredAccounts::is_ip_banned(std::string_view ip, std::int64_t now)
{
    auto const banned = m_db.scalar_int64(
        "SELECT 1 FROM ip_ban WHERE (ip = ? OR ip = ?) AND (expires_at IS NULL OR expires_at > ?)", ip, db::banned_range(ip), now);
    if (!banned)
        return cm::unexpected(report(banned.error()));
    return banned->has_value();
}

cm::expected<AppliedEvent, store::Error> StoredAccounts::apply(
    LoginEvent const& event, std::int64_t now, WrongPassPolicy const& policy)
{
    using Result = cm::expected<AppliedEvent, store::Error>;

    if (auto const* success = std::get_if<LoginSucceeded>(&event))
        return db::record_login(m_db, *success, now).transform([] { return AppliedEvent{}; });

    auto const* wrong = std::get_if<WrongPassword>(&event);
    if (wrong == nullptr)
        return AppliedEvent{};

    return db::atomically(m_db, [&]() -> Result {
        if (auto const raised =
                m_db.exec("UPDATE account SET failed_logins = failed_logins + 1 WHERE account_id = ?", wrong->account_id);
            !raised)
            return cm::unexpected(raised.error());
        auto const counter = m_db.scalar_int64("SELECT failed_logins FROM account WHERE account_id = ?", wrong->account_id);
        if (!counter)
            return cm::unexpected(counter.error());
        if (!counter->has_value())
            return AppliedEvent{}; // deleted meanwhile
        AppliedEvent applied;
        applied.failed_logins = static_cast<std::uint32_t>(counter->value_or(0));

        if (policy.max_count == 0 || applied.failed_logins < policy.max_count)
            return applied;

        auto const expires_at = now + policy.ban_time.count();
        auto const reason = std::format("{} wrong passwords in a row", applied.failed_logins);
        if (policy.target == WrongPassPolicy::Target::ip)
        {
            auto const banned = db::ban_address(m_db, wrong->ip, now, expires_at, automatic_ban_author, reason, false);
            if (!banned)
                return cm::unexpected(banned.error());
            applied.ban = AppliedEvent::Ban::ip;
        }
        else
        {
            auto const banned = db::add_account_ban(m_db, wrong->account_id, now, expires_at, automatic_ban_author, reason);
            if (!banned)
                return cm::unexpected(banned.error());
            applied.ban = AppliedEvent::Ban::account;
        }
        if (auto const reset = m_db.exec("UPDATE account SET failed_logins = 0 WHERE account_id = ?", wrong->account_id);
            !reset)
            return cm::unexpected(reset.error());
        applied.failed_logins = 0;
        return applied;
    });
}

cm::expected<int, store::Error> StoredAccounts::purge_expired_ip_bans(std::int64_t now)
{
    return m_db.exec("DELETE FROM ip_ban WHERE expires_at IS NOT NULL AND expires_at <= ?", now);
}

// --- Realms ---------------------------------------------------------------------------------------------------

std::vector<RealmEntry> StoredRealms::realms() const
{
    auto read = db::read_realms(m_db);
    if (!read)
    {
        if (m_on_error)
            m_on_error(read.error());
        return {};
    }
    return std::move(read->realms);
}

std::uint8_t StoredRealms::character_count(std::uint32_t /*account_id*/, std::uint32_t /*realm_id*/) const
{
    return 0;
}

cm::expected<void, store::Error> db::record_login(store::Database& db, LoginSucceeded const& login, std::int64_t now)
{
    return atomically(db, [&]() -> cm::expected<void, store::Error> {
        // Asked, not guessed from the number of rows changed: MySQL does not count a row that was so already.
        auto const known = db.scalar_int64("SELECT 1 FROM account WHERE account_id = ?", login.account_id);
        if (!known)
            return cm::unexpected(known.error());
        if (!known->has_value())
            return {};
        auto const updated = db.exec("UPDATE account SET failed_logins = 0, last_locale = ?, last_os = ?, "
                                     "last_platform = ? WHERE account_id = ?",
            login.locale, login.os, login.platform, login.account_id);
        if (!updated)
            return cm::unexpected(updated.error());
        if (login.reconnect)
            return {};
        auto const logged = add_logon(db, login.account_id, login.ip, now, login.build);
        if (!logged)
            return cm::unexpected(logged.error());
        return {};
    });
}

std::vector<std::uint16_t> default_builds(std::int64_t expansion)
{
    switch (expansion)
    {
    case 0:
        return {5875, 6005, 6141};
    case 1:
        return {8606};
    case 2:
        return {12340};
    default:
        return {};
    }
}

std::vector<std::uint16_t> parse_builds(std::string_view text)
{
    std::vector<std::uint16_t> out;
    while (!text.empty())
    {
        auto const start = text.find_first_not_of(' ');
        if (start == std::string_view::npos)
            break;
        text.remove_prefix(start);
        auto const end = std::min(text.find(' '), text.size());
        auto const word = text.substr(0, end);
        std::uint16_t build = 0;
        auto const [ptr, ec] = std::from_chars(word.data(), word.data() + word.size(), build);
        if (ec == std::errc{} && ptr == word.data() + word.size() && build != 0)
            out.push_back(build);
        text.remove_prefix(end);
    }
    return out;
}

} // namespace cm::login
