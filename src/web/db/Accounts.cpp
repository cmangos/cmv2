// SPDX-License-Identifier: MIT
#include "web/db/Accounts.h"

#include <algorithm>
#include <utility>

namespace cm::web
{

namespace
{

template <class T>
cm::expected<T, Refusal> failed(store::Error error)
{
    return cm::unexpected(Refusal{std::move(error)});
}

constexpr std::string_view columns = "account_id, name, salt, password_key, cost_log_n, cost_r, cost_p, has_default_password, created_at, changed_at";

} // namespace

bool is_valid_name(std::string_view name) noexcept
{
    return !name.empty() && name.size() <= max_name && std::ranges::all_of(name, [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
    });
}

std::string name_key(std::string_view name)
{
    std::string out{name};
    for (auto& c : out)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    return out;
}

cm::expected<std::vector<Account>, store::Error> read_accounts(store::Database& db)
{
    auto rows = db.query("SELECT " + std::string{columns} + " FROM web_account ORDER BY account_id");
    if (!rows)
        return cm::unexpected(rows.error());
    std::vector<Account> out;
    while (true)
    {
        auto const row = rows->next();
        if (!row)
            return cm::unexpected(row.error());
        if (!*row)
            return out;
        Account one;
        one.id = rows->int64(0);
        one.name = rows->text(1);
        auto const salt = rows->fixed_blob<16>(2);
        auto const key = rows->fixed_blob<32>(3);
        if (!salt || !key)
            return cm::unexpected(store::Error{store::ErrorKind::io, 0, "the password of " + one.name + " is damaged"});
        one.password.salt = *salt;
        one.password.key = *key;
        one.password.cost = {static_cast<std::uint32_t>(rows->int64(4)), static_cast<std::uint32_t>(rows->int64(5)),
            static_cast<std::uint32_t>(rows->int64(6))};
        one.has_default_password = rows->int64(7) != 0;
        one.created_at = rows->int64(8);
        one.changed_at = rows->int64(9);
        out.push_back(std::move(one));
    }
}

cm::expected<std::vector<Session>, store::Error> read_sessions(store::Database& db)
{
    auto rows = db.query("SELECT token_key, account_id, opened_at, used_at FROM web_session");
    if (!rows)
        return cm::unexpected(rows.error());
    std::vector<Session> out;
    while (true)
    {
        auto const row = rows->next();
        if (!row)
            return cm::unexpected(row.error());
        if (!*row)
            return out;
        if (auto const key = rows->fixed_blob<32>(0))
            out.push_back({*key, rows->int64(1), rows->int64(2), rows->int64(3)});
    }
}

cm::expected<void, store::Error> put_session(store::Database& db, Session const& session)
{
    return db.upsert("web_session", "token_key", "account_id, opened_at, used_at", session.key, session.account, session.opened_at, session.used_at)
        .transform([](int) {});
}

cm::expected<void, store::Error> remove_session(store::Database& db, std::array<std::uint8_t, 32> const& key)
{
    return db.exec("DELETE FROM web_session WHERE token_key = ?1", key).transform([](int) {});
}

cm::expected<std::int64_t, Refusal> add_account(store::Database& db, Account const& account)
{
    auto const key = name_key(account.name);
    // Asked first: a row that is refused ends the transaction of some servers. There is one writer.
    auto const taken = db.scalar_int64("SELECT account_id FROM web_account WHERE name_key = ?1", key);
    if (!taken)
        return failed<std::int64_t>(taken.error());
    if (*taken)
        return cm::unexpected(Refusal{Refused::taken});
    auto const& [salt, password_key, cost] = account.password;
    auto const added = db.exec("INSERT INTO web_account (name, name_key, salt, password_key, cost_log_n, cost_r, cost_p, has_default_password, "
                               "created_at, changed_at) VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10)",
        account.name, key, salt, password_key, cost.log_n, cost.r, cost.p, account.has_default_password, account.created_at, account.changed_at);
    if (!added)
        return failed<std::int64_t>(added.error());
    return db.last_insert_id();
}

cm::expected<void, Refusal> set_password(store::Database& db, std::int64_t id, Password const& password, std::int64_t now)
{
    auto const changed = db.exec("UPDATE web_account SET salt = ?1, password_key = ?2, cost_log_n = ?3, cost_r = ?4, cost_p = ?5, "
                                 "has_default_password = 0, changed_at = ?6 WHERE account_id = ?7",
        password.salt, password.key, password.cost.log_n, password.cost.r, password.cost.p, now, id);
    if (!changed)
        return failed<void>(changed.error());
    if (*changed == 0)
        return cm::unexpected(Refusal{Refused::unknown});
    if (auto const ended = db.exec("DELETE FROM web_session WHERE account_id = ?1", id); !ended)
        return failed<void>(ended.error());
    return {};
}

cm::expected<void, Refusal> remove_account(store::Database& db, std::int64_t id)
{
    auto const others = db.scalar_int64("SELECT count(*) FROM web_account WHERE account_id <> ?1", id);
    if (!others)
        return failed<void>(others.error());
    if (others->value_or(0) == 0)
        return cm::unexpected(Refusal{Refused::last_one});
    auto const removed = db.exec("DELETE FROM web_account WHERE account_id = ?1", id);
    if (!removed)
        return failed<void>(removed.error());
    if (*removed == 0)
        return cm::unexpected(Refusal{Refused::unknown});
    return {};
}

} // namespace cm::web
