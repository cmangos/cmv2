// SPDX-License-Identifier: MIT
#include "rules/Database.h"

#include <cm/store/Tables.h>

#include <algorithm>
#include <array>
#include <exception>
#include <filesystem>
#include <format>
#include <utility>
#include <variant>

namespace cm::rules
{

namespace
{

constexpr std::string_view rule_table = "rule";
constexpr std::string_view value_column = "value";
constexpr int last_kind = static_cast<int>(Who::event);

template <class Row>
cm::expected<void, store::Error> each(cm::expected<store::Statement, store::Error> statement, Row const& row)
{
    if (!statement)
        return cm::unexpected(statement.error());
    for (;;)
    {
        auto const more = statement->next();
        if (!more)
            return cm::unexpected(more.error());
        if (!*more)
            return {};
        row(*statement);
    }
}

// The text of a number, the same on every machine; read back, it is the same number.
std::string text_of(double value)
{
    return std::format("{}", value);
}

std::optional<double> number_of(std::string_view text)
{
    double value = 0;
    std::size_t used = 0;
    try
    {
        value = std::stod(std::string{text}, &used);
    }
    catch (std::exception const&)
    {
        return std::nullopt;
    }
    return used == text.size() ? std::optional{value} : std::nullopt;
}

cm::expected<void, store::Error> count_a_change(store::Database& db)
{
    auto const done = db.exec("UPDATE state SET revision = revision + 1 WHERE id = 1");
    return done ? cm::expected<void, store::Error>{} : cm::unexpected(done.error());
}

// What is in the table is what the program says; written again only when it is not.
cm::expected<void, store::Error> write_originals(store::Database& db)
{
    std::size_t same = 0;
    std::size_t there = 0;
    if (auto const read = each(db.query("SELECT rule_name, original, min_value, max_value, unit, description FROM rule"),
            [&](store::Statement& row) {
                ++there;
                auto const* const def = find_rule(row.text(0));
                if (def != nullptr && row.real(1) == def->original && row.real(2) == def->min && row.real(3) == def->max && row.text(4) == def->unit &&
                    row.text(5) == def->description)
                    ++same;
            });
        !read)
        return read;
    if (same == all.size() && there == all.size())
        return {};
    auto whole = db.begin();
    if (!whole)
        return cm::unexpected(whole.error());
    if (auto const gone = db.exec("DELETE FROM rule"); !gone)
        return cm::unexpected(gone.error());
    for (auto const& def : all)
        if (auto const done = db.exec("INSERT INTO rule (rule_name, original, min_value, max_value, unit, description) VALUES (?1, ?2, ?3, ?4, ?5, ?6)", def.name,
                def.original, def.min, def.max, def.unit, def.description);
            !done)
            return cm::unexpected(done.error());
    if (auto const counted = count_a_change(db); !counted)
        return counted;
    return whole->commit();
}

// Inside one transaction: what is done, and the count of it.
template <class Work>
cm::expected<int, store::Error> written(store::Database& db, Work const& work)
{
    auto whole = db.begin();
    if (!whole)
        return cm::unexpected(whole.error());
    auto const done = work();
    if (!done)
        return cm::unexpected(done.error());
    if (*done != 0)
        if (auto const counted = count_a_change(db); !counted)
            return cm::unexpected(counted.error());
    if (auto const kept = whole->commit(); !kept)
        return cm::unexpected(kept.error());
    return *done;
}

} // namespace

store::Schema schema()
{
    using namespace store;
    auto changed = table("changed",
        {integer("change_id").auto_increment(), integer("realm_id").at_least(0), text("table_name", 64).not_empty(), text("row_key", 128), text("column_name", 64).not_empty(),
            integer("multiplies").between(0, 1), text("new_value"), integer("author_kind").between(0, last_kind), text("author", 64), integer("changed_at")});
    return Schema{application_id,
        {{1, "the rules of the game, and what is changed of them",
            {create_table(table("rule", {text("rule_name", 64).primary_key(), real("original"), real("min_value"), real("max_value"), text("unit", 32), text("description")})),
                create_table(std::move(changed)),
                create_index(unique_index("changed_once_by_each", "changed", {"realm_id", "table_name", "row_key", "column_name", "author_kind", "author"})),
                create_table(table("state", {integer("id").primary_key().between(1, 1), integer("revision")})),
                Operation{Step{[](Database& db) -> cm::expected<void, Error> {
                    auto const done = db.exec("INSERT INTO state (id, revision) VALUES (1, 1)");
                    return done ? cm::expected<void, Error>{} : cm::unexpected(done.error());
                }}}}}}};
}

cm::expected<store::Database, store::Error> open_database(store::Place const& place, std::string_view software, std::int64_t now)
{
    auto const* const file = std::get_if<std::filesystem::path>(&place);
    auto db = file != nullptr ? store::Database::open(*file) : store::Database::connect(std::get<store::ServerOptions>(place));
    if (!db)
        return cm::unexpected(std::move(db).error());
    if (auto migrated = store::migrate(*db, schema(), {.binary_version = software, .now = now, .backup = true}); !migrated)
        return cm::unexpected(std::move(migrated).error());
    if (auto const originals = write_originals(*db); !originals)
        return cm::unexpected(originals.error());
    return std::move(*db);
}

bool makes_sense(RuleDef const& rule, How how, double value) noexcept
{
    return how == How::sets ? value >= rule.min && value <= rule.max : value >= 0 && value <= most_times;
}

cm::expected<std::vector<Change>, store::Error> changes(store::Database& db)
{
    std::vector<Change> out;
    auto const read = each(db.query("SELECT row_key, realm_id, multiplies, new_value, author_kind, author, changed_at FROM changed WHERE table_name = ?1 AND "
                                    "column_name = ?2 ORDER BY row_key, author_kind, multiplies, change_id",
                               rule_table, value_column),
        [&](store::Statement& row) {
            // One that this version does not know, or that is not a number that makes sense: written by hand. As if it were not there.
            auto const* const def = find_rule(row.text(0));
            auto const how = row.int64(2) != 0 ? How::multiplies : How::sets;
            auto const value = number_of(row.text(3));
            if (def == nullptr || !value || !makes_sense(*def, how, *value))
                return;
            out.push_back({.rule = std::string{def->name}, .realm = row.int64(1), .how = how, .value = *value,
                .by = {.who = static_cast<Who>(row.int64(4)), .name = row.text(5)}, .at = row.int64(6)});
        });
    if (!read)
        return cm::unexpected(read.error());
    return out;
}

Rules final_values(std::vector<Change> const& changed, std::int64_t realm)
{
    // The same author has something for this very realm.
    auto const gives_way = [&](Change const& one) {
        return one.realm == every_realm && realm != every_realm && std::ranges::any_of(changed, [&](Change const& other) {
            return other.realm == realm && other.rule == one.rule && other.by.who == one.by.who && other.by.name == one.by.name;
        });
    };
    std::array<double, all.size()> values{};
    std::ranges::transform(all, values.begin(), &RuleDef::original);
    for (auto const& one : changed)
    {
        if ((one.realm != every_realm && one.realm != realm) || gives_way(one))
            continue;
        auto& value = values.at(static_cast<std::size_t>(find_rule(one.rule)->rule));
        value = one.how == How::sets ? one.value : value * one.value;
    }
    Rules out;
    for (auto const& def : all)
        out.set(def.rule, std::clamp(values.at(static_cast<std::size_t>(def.rule)), def.min, def.max));
    return out;
}

cm::expected<Rules, store::Error> read_rules(store::Database& db, std::int64_t realm)
{
    auto const changed = changes(db);
    if (!changed)
        return cm::unexpected(changed.error());
    return final_values(*changed, realm);
}

cm::expected<std::int64_t, store::Error> revision(store::Database& db)
{
    auto const found = db.scalar_int64("SELECT revision FROM state WHERE id = 1");
    if (!found)
        return cm::unexpected(found.error());
    return found->value_or(0);
}

cm::expected<void, store::Error> change(store::Database& db, Rule rule, std::int64_t realm, How how, double value, Author const& by, std::int64_t now)
{
    auto const& def = all.at(static_cast<std::size_t>(rule));
    // Taken away then written: the last one to speak is the last by its number.
    auto const done = written(db, [&]() -> cm::expected<int, store::Error> {
        if (auto const gone = db.exec("DELETE FROM changed WHERE realm_id = ?1 AND table_name = ?2 AND row_key = ?3 AND column_name = ?4 AND author_kind = ?5 AND author = ?6",
                realm, rule_table, def.name, value_column, by.who, by.name);
            !gone)
            return gone;
        return db.exec("INSERT INTO changed (realm_id, table_name, row_key, column_name, multiplies, new_value, author_kind, author, changed_at) VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9)",
            realm, rule_table, def.name, value_column, how == How::multiplies, text_of(value), by.who, by.name, now);
    });
    return done ? cm::expected<void, store::Error>{} : cm::unexpected(done.error());
}

cm::expected<int, store::Error> take_back(store::Database& db, Rule rule, std::int64_t realm, Who who)
{
    return written(db, [&] {
        return db.exec("DELETE FROM changed WHERE realm_id = ?1 AND table_name = ?2 AND row_key = ?3 AND column_name = ?4 AND author_kind = ?5", realm, rule_table,
            all.at(static_cast<std::size_t>(rule)).name, value_column, who);
    });
}

cm::expected<int, store::Error> take_back(store::Database& db, Author const& by)
{
    return written(db, [&] { return db.exec("DELETE FROM changed WHERE author_kind = ?1 AND author = ?2", by.who, by.name); });
}

} // namespace cm::rules
