// SPDX-License-Identifier: MIT
#include "web/db/Database.h"

#include "web/db/Accounts.h"

#include <cm/store/Tables.h>

#include <filesystem>
#include <utility>
#include <variant>
#include <vector>

namespace cm::web
{

store::Schema schema()
{
    using namespace store;
    auto salt = blob("salt", 16);
    auto key = blob("password_key", 32);
    std::vector<Operation> first{
        create_table(table("setting", {text("setting_key", 128).primary_key(), text("value"), integer("updated_at")})),
        create_table(table("web_account",
            {integer("account_id").auto_increment(), text("name", max_name).not_empty(), text("name_key", max_name).not_empty().unique(),
                salt.exact_length(), key.exact_length(), integer("cost_log_n").between(1, 20), integer("cost_r").between(1, 32),
                integer("cost_p").between(1, 16), integer("has_default_password").between(0, 1), integer("created_at"), integer("changed_at")}))};
    auto fingerprint = blob("token_key", 32);
    fingerprint.primary_key().exact_length();
    first.push_back(create_table(table("web_session",
        {fingerprint, integer("account_id").references("web_account", "account_id", OnDelete::cascade), integer("opened_at"), integer("used_at")})));
    return Schema{application_id, {{1, "the accounts of the page", std::move(first)}}};
}

cm::expected<Opened, store::Error> open_database(store::Place const& place, std::string_view software, std::int64_t now)
{
    auto const* const file = std::get_if<std::filesystem::path>(&place);
    auto db = file != nullptr ? store::Database::open(*file) : store::Database::connect(std::get<store::ServerOptions>(place));
    if (!db)
        return cm::unexpected(std::move(db).error());
    auto migrated = store::migrate(*db, schema(), {.binary_version = software, .now = now, .backup = true});
    if (!migrated)
        return cm::unexpected(std::move(migrated).error());
    return Opened{std::move(*db), std::move(*migrated)};
}

} // namespace cm::web
