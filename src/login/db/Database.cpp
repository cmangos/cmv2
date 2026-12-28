// SPDX-License-Identifier: MIT
#include "login/db/Database.h"

#include "login/db/Settings.h"

#include <cm/crypto/Srp6.h>
#include <cm/link/Limits.h>

#include <variant>
#include <vector>

namespace cm::login::db
{

namespace
{

namespace limits = link::limits;

constexpr std::string_view login_secret_name = "login.server_secret";
constexpr std::uint32_t name_size = 64;    // who banned, the name of a secret
constexpr std::uint32_t reason_size = 255; // characters

store::Column yes_or_no(std::string name, int by_default)
{
    auto column = store::integer(std::move(name));
    column.between(0, 1).default_value(by_default);
    return column;
}

store::Column account_ref()
{
    auto column = store::integer("account_id");
    column.references("account", "account_id", store::OnDelete::cascade);
    return column;
}

store::Column realm_ref()
{
    auto column = store::integer("realm_id");
    column.references("realm", "realm_id", store::OnDelete::cascade);
    return column;
}

std::vector<store::Migration> migrations()
{
    using namespace store;
    std::vector<Operation> first;
    first.push_back(create_table(
        table("setting", {text("setting_key", 128).primary_key(), text("value"), integer("updated_at")})));
    first.push_back(create_table(
        table("secret", {text("secret_name", name_size).primary_key(), blob("value"), integer("created_at")})));

    auto account = table("account",
        {integer("account_id").auto_increment(), text("username", limits::account_name).unique().not_empty(),
            blob("salt", crypto::srp6::salt_size).exact_length(), blob("verifier", crypto::srp6::key_size).exact_length(),
            integer("security_level").between(0, limits::max_security).default_value(0),
            integer("expansion").at_least(0).default_value(2), text("email", limits::email).default_value(""),
            yes_or_no("is_locked", 0), text("locked_ip", limits::address).default_value(""),
            integer("muted_until").nullable(), integer("flags").between(0, 0xFFFFFFFF).default_value(0),
            text("totp_secret", 64).default_value(""), integer("failed_logins").at_least(0).default_value(0),
            text("last_locale", 4).default_value(""), text("last_os", 4).default_value(""),
            text("last_platform", 4).default_value(""), integer("created_at")});
    account.check("username = UPPER(username)");
    first.push_back(create_table(std::move(account)));

    first.push_back(create_table(table("account_ban",
        {integer("ban_id").auto_increment(), account_ref(), integer("created_at"), integer("expires_at").nullable(),
            text("author", name_size).default_value(""), text("reason", reason_size).default_value(""),
            integer("lifted_at").nullable(), text("lifted_by", name_size).nullable()})));
    first.push_back(create_index(index("ix_account_ban_account", "account_ban", {"account_id"})));
    first.push_back(create_table(table("ip_ban",
        {text("ip", limits::address).not_empty().primary_key(), integer("created_at"), integer("expires_at").nullable(),
            text("author", name_size).default_value(""), text("reason", reason_size).default_value("")})));
    first.push_back(create_table(table("account_logon",
        {integer("logon_id").auto_increment(), account_ref(), text("ip", limits::address), integer("logged_at")})));
    first.push_back(create_index(index("ix_account_logon_account", "account_logon", {"account_id", "logged_at"})));

    // A new realm works for a 3.3.5a client with nothing more to set.
    first.push_back(create_table(table("realm",
        {integer("realm_id").between(limits::min_realm_id, limits::max_realm_id).primary_key(),
            text("name", limits::name).not_empty(), text("name_key", limits::name).unique(),
            integer("expansion").at_least(0).default_value(2), integer("realm_type").between(0, 255).default_value(0),
            integer("timezone").between(0, 255).default_value(1), integer("flags").between(0, 255).default_value(0),
            integer("allowed_security").between(0, limits::max_security).default_value(0),
            text("address", limits::host).not_empty().default_value("127.0.0.1"),
            integer("port").between(1, 65535).default_value(8085), yes_or_no("is_online", 1)})));
    auto realm_build = table("realm_build", {realm_ref(), integer("build").between(1, 65535)});
    realm_build.primary_key({"realm_id", "build"});
    first.push_back(create_table(std::move(realm_build)));
    auto realm_setting = table("realm_setting", {realm_ref(), text("setting_key", limits::setting_key).not_empty(),
                                                    text("value"), integer("updated_at")});
    realm_setting.primary_key({"realm_id", "setting_key"}).check("setting_key = LOWER(setting_key)");
    first.push_back(create_table(std::move(realm_setting)));

    // An account may use any client unless it is limited to some: it was "up to an expansion".
    std::vector<Operation> second;
    second.push_back(add_column("account", text("clients", name_size).default_value("")));
    second.push_back(sql("UPDATE account SET clients = CASE expansion WHEN 0 THEN 'classic' WHEN 1 THEN 'classic tbc' ELSE '' END"));
    second.push_back(drop_column("account", "expansion"));
    return {{1, "accounts, bans, logons, realms", std::move(first)}, {2, "the clients an account may use", std::move(second)}};
}

} // namespace

store::Schema schema()
{
    return store::Schema{application_id, migrations()};
}

cm::expected<store::MigrationReport, store::Error> migrate(
    store::Database& db, std::string_view software, std::int64_t now)
{
    return store::migrate(db, schema(), {.binary_version = software, .now = now, .backup = true});
}

cm::expected<Opened, store::Error> open_database(store::Place const& place, std::string_view software, std::int64_t now)
{
    auto const* const file = std::get_if<std::filesystem::path>(&place);
    auto db = file != nullptr ? store::Database::open(*file) : store::Database::connect(std::get<store::ServerOptions>(place));
    if (!db)
        return cm::unexpected(std::move(db).error());
    auto report = migrate(*db, software, now);
    if (!report)
        return cm::unexpected(std::move(report).error());
    return Opened{std::move(*db), std::move(*report)};
}

cm::expected<store::Settings, store::Error> load_settings(store::Database& db)
{
    return store::Settings::load(db, setting::all);
}

cm::expected<ServerSecret, store::Error> login_secret(
    store::Database& db, crypto::RandomSource& random, std::int64_t now)
{
    return db.transaction([&]() -> cm::expected<ServerSecret, store::Error> {
        auto stored = db.query("SELECT value FROM secret WHERE secret_name = ?", login_secret_name);
        if (!stored)
            return cm::unexpected(std::move(stored).error());
        auto const row = stored->next();
        if (!row)
            return cm::unexpected(row.error());
        if (*row)
        {
            if (auto const value = stored->fixed_blob<std::tuple_size_v<ServerSecret>>(0))
                return *value;
            return cm::unexpected(store::Error{store::ErrorKind::sql, 0, "the login secret has a wrong size"});
        }
        stored->reset();
        auto secret = crypto::random_array<std::tuple_size_v<ServerSecret>>(random);
        if (!secret)
            return cm::unexpected(store::Error{store::ErrorKind::io, 0, "no random bytes for the login secret"});
        auto const written = db.exec(
            "INSERT INTO secret (secret_name, value, created_at) VALUES (?, ?, ?)", login_secret_name, *secret, now);
        if (!written)
            return cm::unexpected(written.error());
        return *secret;
    });
}

cm::expected<bool, store::Error> ban_address(store::Database& db, std::string_view ip, std::int64_t created_at,
    std::optional<std::int64_t> expires_at, std::string_view author, std::string_view reason, bool replace)
{
    if (!replace)
    {
        // A ban for good stays, so does a longer one.
        auto const longer = db.scalar_int64("SELECT 1 FROM ip_ban WHERE ip = ? AND (expires_at IS NULL OR expires_at >= ?)",
            ip, expires_at.value_or(INT64_MAX));
        if (!longer)
            return cm::unexpected(longer.error());
        if (longer->has_value())
            return false;
    }
    auto const written =
        db.upsert("ip_ban", "ip", "created_at, expires_at, author, reason", ip, created_at, expires_at, author, reason);
    if (!written)
        return cm::unexpected(written.error());
    return true;
}

cm::expected<std::int64_t, store::Error> add_account_ban(store::Database& db, std::int64_t account_id,
    std::int64_t created_at, std::optional<std::int64_t> expires_at, std::string_view author, std::string_view reason)
{
    auto const inserted = db.exec(
        "INSERT INTO account_ban (account_id, created_at, expires_at, author, reason) VALUES (?, ?, ?, ?, ?)", account_id,
        created_at, expires_at, author, reason);
    if (!inserted)
        return cm::unexpected(inserted.error());
    return db.last_insert_id();
}

cm::expected<std::int64_t, store::Error> add_logon(
    store::Database& db, std::int64_t account_id, std::string_view ip, std::int64_t logged_at)
{
    auto const inserted =
        db.exec("INSERT INTO account_logon (account_id, ip, logged_at) VALUES (?, ?, ?)", account_id, ip, logged_at);
    if (!inserted)
        return cm::unexpected(inserted.error());
    return db.last_insert_id();
}

cm::expected<void, store::Error> remove_account(store::Database& db, std::int64_t account_id)
{
    if (auto const deleted = db.exec("DELETE FROM account WHERE account_id = ?", account_id); !deleted)
        return cm::unexpected(deleted.error());
    return {};
}

std::string ascii_lower(std::string_view text)
{
    std::string out{text};
    for (auto& c : out)
    {
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

// A part of a transaction is a savepoint inside the one of the writer's job. SQLite and PostgreSQL stack two of the same name,
// and PostgreSQL's driver must know of ours (it keeps one of its own around each statement); MySQL forgets the first of two of
// the same name, so ours has another one there.
namespace detail
{

cm::expected<void, store::Error> begin_part(store::Database& db)
{
    return db.engine() == store::Engine::mysql ? db.execute_script("SAVEPOINT cm_part") : db.savepoint();
}

void undo_part(store::Database& db) noexcept
{
    // A failure here is the connection's or the disk's: the transaction itself fails next.
    if (db.engine() == store::Engine::mysql)
    {
        (void)db.execute_script("ROLLBACK TO SAVEPOINT cm_part");
        (void)db.execute_script("RELEASE SAVEPOINT cm_part");
        return;
    }
    (void)db.rollback_to_savepoint();
    (void)db.release_savepoint();
}

cm::expected<void, store::Error> end_part(store::Database& db)
{
    return db.engine() == store::Engine::mysql ? db.execute_script("RELEASE SAVEPOINT cm_part") : db.release_savepoint();
}

} // namespace detail

} // namespace cm::login::db
