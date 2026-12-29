// SPDX-License-Identifier: MIT
#include "vault/db/Database.h"

#include <cm/link/Expansion.h>
#include <cm/link/Limits.h>
#include <cm/link/msg/Realm.h>
#include <cm/store/Tables.h>

#include <filesystem>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace cm::vault
{

namespace
{

namespace limits = cm::link::limits;
using namespace cm::store;

constexpr std::uint32_t name_length = link::msg::max_name_characters;
constexpr std::uint32_t name_key_length = 2 * name_length; // a letter may become two in lower case

Column byte(std::string name)
{
    auto column = integer(std::move(name));
    column.between(0, 255);
    return column;
}

Column realm_ref()
{
    auto column = integer("realm_id");
    column.references("realm", "realm_id");
    return column;
}

// The key of a table that holds one row per character.
Column character_ref()
{
    auto column = integer("character_id");
    column.primary_key().references("character_identity", "character_id", OnDelete::cascade);
    return column;
}

std::vector<Migration> migrations()
{
    std::vector<Operation> first;
    first.push_back(create_table(
        table("setting", {text("setting_key", limits::setting_key).primary_key(), text("value"), integer("updated_at")})));
    first.push_back(create_table(table("realm",
        {integer("realm_id").between(limits::min_realm_id, limits::max_realm_id).primary_key(),
            integer("expansion").between(0, static_cast<std::int64_t>(link::expansion_count) - 1),
            text("place", limits::text).default_value("")})));

    // Not "character": the word is taken in MySQL.
    first.push_back(create_table(table("character_identity",
        {integer("character_id").auto_increment(), realm_ref(), integer("account_id").at_least(1),
            text("name", name_length).not_empty(), text("name_key", name_key_length).not_empty(), byte("race"), byte("class"), integer("gender").between(0, 1), byte("skin"),
            byte("face"), byte("hair_style"), byte("hair_color"), byte("facial_style"), integer("created_at"),
            integer("deleted_at").nullable()})));
    first.push_back(create_index(index("ix_character_account", "character_identity", {"account_id", "realm_id"})));
    first.push_back(create_index(index("ix_character_search", "character_identity", {"realm_id", "name_key"})));

    auto in_use = integer("character_id");
    in_use.unique().references("character_identity", "character_id", OnDelete::cascade);
    auto name = table("character_name", {realm_ref(), text("name_key", name_key_length).not_empty(), in_use});
    name.primary_key({"realm_id", "name_key"});
    first.push_back(create_table(std::move(name)));
    auto reserved = table("reserved_name", {realm_ref(), text("name_key", name_key_length).not_empty(), integer("added_at")});
    reserved.primary_key({"realm_id", "name_key"});
    first.push_back(create_table(std::move(reserved)));

    auto place = table("character_place",
        {character_ref(), integer("map_id").at_least(0), integer("zone_id").at_least(0), real("pos_x"), real("pos_y"), real("pos_z"),
            real("orientation"), integer("instance_id").nullable(), integer("return_map_id").nullable(), real("return_x").nullable(),
            real("return_y").nullable(), real("return_z").nullable(), real("return_o").nullable()});
    place.check("(return_map_id IS NULL) = (return_x IS NULL)");
    first.push_back(create_table(std::move(place)));
    first.push_back(create_table(table("character_progress",
        {character_ref(), integer("level").between(1, 255), integer("xp").at_least(0).default_value(0),
            integer("money").at_least(0).default_value(0), integer("health").at_least(0),
            integer("played_total").at_least(0).default_value(0), integer("played_level").at_least(0).default_value(0),
            integer("logout_at").nullable()})));

    std::vector<Operation> second;
    second.push_back(create_table(table("character_lease",
        {character_ref(), integer("epoch").at_least(0).default_value(0), integer("last_seq").at_least(0).default_value(0),
            integer("needs_full").between(0, 1).default_value(0), integer("process_id").nullable(), integer("granted_at").nullable(),
            integer("set_aside_at").nullable(), text("set_aside_why", limits::text).nullable()})));
    second.push_back(add_column("character_identity", integer("must_rename").between(0, 1).default_value(0)));
    return {{1, "realms, characters, names", std::move(first)}, {2, "who holds a character", std::move(second)}};
}

} // namespace

Schema schema()
{
    return Schema{application_id, migrations()};
}

cm::expected<MigrationReport, Error> migrate(Database& db, std::string_view software, std::int64_t now)
{
    return store::migrate(db, schema(), {.binary_version = software, .now = now, .backup = true});
}

cm::expected<Opened, Error> open_database(Place const& place, std::string_view software, std::int64_t now)
{
    auto const* const file = std::get_if<std::filesystem::path>(&place);
    auto db = file != nullptr ? Database::open(*file) : Database::connect(std::get<ServerOptions>(place));
    if (!db)
        return cm::unexpected(std::move(db).error());
    auto report = migrate(*db, software, now);
    if (!report)
        return cm::unexpected(std::move(report).error());
    return Opened{std::move(*db), std::move(*report)};
}

} // namespace cm::vault
