// SPDX-License-Identifier: MIT
#include "login/db/tests/TestData.h"

#include "login/db/Database.h"
#include "login/db/Settings.h"

#include <cm/crypto/Srp6.h>
#include <cm/store/Settings.h>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <stdexcept>
#include <utility>

namespace cm::login::test
{

namespace
{

std::string lower(std::string_view text)
{
    std::string out{text};
    for (auto& c : out)
    {
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

} // namespace

cm::expected<std::uint32_t, store::Error> insert_account(
    store::Database& db, NewAccount const& account, crypto::RandomSource& random, std::int64_t now)
{
    if (!db.in_transaction())
        return db.transaction([&] { return insert_account(db, account, random, now); });
    auto const credentials = crypto::srp6::make_credentials(account.name, account.password, random);
    if (!credentials)
        return cm::unexpected(store::Error{store::ErrorKind::sql, 0, "make_credentials failed"});
    auto const name = crypto::srp6::upper_latin(account.name);
    auto const inserted = db.exec("INSERT INTO account (username, salt, verifier, security_level, created_at, totp_secret, "
                                  "is_locked, locked_ip) VALUES (?, ?, ?, ?, ?, ?, ?, ?)",
        name, credentials->salt, credentials->verifier, account.gm_level, now, account.totp_secret, account.locked,
        account.locked_ip);
    if (!inserted)
        return cm::unexpected(inserted.error());
    auto const id = db.last_insert_id();
    if (!account.id || *account.id == id)
        return static_cast<std::uint32_t>(id);
    // An id of its own, as an import gives them.
    if (auto const moved = db.exec("UPDATE account SET account_id = ? WHERE account_id = ?", *account.id, id); !moved)
        return cm::unexpected(moved.error());
    if (auto const next = db.continue_ids("account", "account_id"); !next)
        return cm::unexpected(next.error());
    return *account.id;
}

cm::expected<void, store::Error> fill_accounts_and_realms(store::Database& db)
{
    crypto::SeededRandom random{42};
    struct Row
    {
        std::uint32_t id;
        std::string_view name;
        std::uint8_t gm_level;
    };
    constexpr std::array<Row, 9> rows{{
        {player_id, "PLAYER", 0},
        {gm_id, "GM", 2},
        {administrator_id, "ADMINISTRATOR", 3},
        {totp_id, "TOTP", 0},
        {banned_id, "BANNED", 0},
        {suspended_id, "SUSPENDED", 0},
        {locked_id, "LOCKED", 0},
        {brute_id, "BRUTE", 0},
        {reset_id, "RESET", 0},
    }};
    return db.transaction([&]() -> cm::expected<void, store::Error> {
        for (auto const& row : rows)
        {
            auto const password = lower(row.name);
            NewAccount account;
            account.id = row.id;
            account.name = row.name;
            account.password = password;
            account.gm_level = row.gm_level;
            if (row.id == totp_id)
                account.totp_secret = data_totp_secret;
            if (row.id == locked_id)
            {
                account.locked = true;
                account.locked_ip = "10.9.8.7";
            }
            if (auto const id = insert_account(db, account, random); !id)
                return cm::unexpected(id.error());
        }
        if (auto const ban = db::add_account_ban(db, banned_id, data_epoch, std::nullopt, "test", "for ever");
            !ban)
            return cm::unexpected(ban.error());
        if (auto const ban = db::add_account_ban(
                db, suspended_id, data_epoch, data_epoch + 10 * 365 * 86400, "test", "ten years");
            !ban)
            return cm::unexpected(ban.error());
        auto const realms = db.execute_script(R"sql(
            INSERT INTO realm (realm_id, name, name_key, expansion, realm_type, timezone, flags, allowed_security,
                               address, port, is_online)
            VALUES (1, 'Orchard', 'orchard', 1, 1, 1, 0, 0, '127.0.0.1', 8085, 1),
                   (2, 'Ashwood', 'ashwood', 0, 0, 1, 0, 0, '127.0.0.1', 8086, 1),
                   (3, 'Northgate', 'northgate', 2, 0, 1, 0, 0, '127.0.0.1', 8087, 0),
                   (4, 'GM Island', 'gm island', 1, 0, 1, 0, 2, '127.0.0.1', 8088, 1);
            INSERT INTO realm_build (realm_id, build) VALUES (3, 12340), (4, 8606);
        )sql");
        return realms;
    });
}

cm::expected<void, store::Error> set_test_settings(store::Database& db, std::uint16_t port)
{
    auto settings = db::load_settings(db);
    if (!settings)
        return cm::unexpected(settings.error());
    std::array<std::pair<std::string_view, std::string>, 6> const values{{
        {setting::login_address.key, "127.0.0.1"},
        {setting::login_port.key, std::to_string(port)},
        {setting::login_step_timeout.key, "3"},
        {setting::wrong_pass_max_count.key, "3"},
        {setting::wrong_pass_ban_type.key, "account"},
        {setting::wrong_pass_ban_time.key, "3600"},
    }};
    for (auto const& [key, value] : values)
    {
        if (auto const done = settings->set(db, key, value, data_epoch); !done)
            return done;
    }
    return {};
}

store::Engine test_engine()
{
    static store::Engine const engine = [] {
        auto const* const name = std::getenv("CM_TEST_ENGINE");
        std::string_view const wanted = name != nullptr ? name : "sqlite";
        if (wanted == "sqlite")
            return store::Engine::sqlite;
        auto const found = wanted == "mysql" ? store::Engine::mysql : store::Engine::postgresql;
        if (cm::test::server_url(found).empty())
        {
            std::fputs("no server given for this engine: skipped\n", stderr);
            std::_Exit(77); // SKIP_RETURN_CODE
        }
        return found;
    }();
    return engine;
}

namespace
{

store::Database open_there(std::optional<store::ServerOptions> const& server)
{
    auto db = server ? store::Database::connect(*server) : store::Database::open_in_memory();
    if (!db)
        throw std::runtime_error{store::describe(db.error())};
    return std::move(*db);
}

} // namespace

TestDatabase::TestDatabase(bool migrated)
    : m_empty(test_engine() == store::Engine::sqlite || migrated ? nullptr : std::make_unique<cm::test::ServerDatabase>(test_engine())),
      m_prepared(test_engine() == store::Engine::sqlite || !migrated ? nullptr : std::make_unique<cm::test::PreparedDatabase>(test_engine(), "login", [](store::ServerOptions const& where) {
          auto db = store::Database::connect(where);
          return db && db::migrate(*db, "test", data_epoch);
      })),
      m_db(open_there(m_empty ? std::optional{m_empty->options()} : m_prepared ? std::optional{m_prepared->options()} : std::nullopt))
{
    if (!migrated)
        return;
    if (auto const report = db::migrate(m_db, "test", data_epoch); !report)
        throw std::runtime_error{store::describe(report.error())};
}

} // namespace cm::login::test
