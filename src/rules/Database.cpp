// SPDX-License-Identifier: MIT
#include "rules/Database.h"

#include <cm/store/Tables.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <filesystem>
#include <format>
#include <limits>
#include <set>
#include <tuple>
#include <utility>
#include <variant>

namespace cm::rules
{

namespace
{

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

std::string columns_of(TableDef const& def)
{
    std::string out;
    for (auto const key : def.keys)
        out += std::format("{}{}_id", out.empty() ? "" : ", ", key);
    for (auto const& value : def.values)
        out += std::format(", {}", value.name);
    return out;
}

cm::expected<Rows, store::Error> rows_of(store::Database& db, TableDef const& def)
{
    Rows out;
    auto const read = each(db.query(std::format("SELECT {} FROM {}", columns_of(def), def.name)), [&](store::Statement& row) {
        Key key{};
        int at = 0;
        for (std::size_t i = 0; i < def.keys.size(); ++i)
            key.at(i) = row.int64(at++);
        std::vector<double> values;
        for (auto const& column : def.values)
        {
            values.push_back(column.real ? row.real(at) : static_cast<double>(row.int64(at)));
            ++at;
        }
        out.emplace(key, std::move(values));
    });
    if (!read)
        return cm::unexpected(read.error());
    return out;
}

cm::expected<void, store::Error> write_rows(store::Database& db, TableDef const& def, Rows const& rows)
{
    if (auto const gone = db.exec(std::format("DELETE FROM {}", def.name)); !gone)
        return cm::unexpected(gone.error());
    std::string places;
    for (std::size_t i = 1; i <= def.keys.size() + def.values.size(); ++i)
        places += std::format("{}?{}", i == 1 ? "" : ", ", i);
    auto statement = db.prepare(std::format("INSERT INTO {} ({}) VALUES ({})", def.name, columns_of(def), places));
    if (!statement)
        return cm::unexpected(statement.error());
    for (auto const& [key, values] : rows)
    {
        int at = 0;
        for (std::size_t i = 0; i < def.keys.size(); ++i)
            if (auto const bound = statement->bind(++at, key.at(i)); !bound)
                return bound;
        for (std::size_t i = 0; i < values.size(); ++i)
            if (auto const bound = def.values[i].real ? statement->bind(++at, values[i]) : statement->bind(++at, static_cast<std::int64_t>(values[i])); !bound)
                return bound;
        if (auto const done = statement->run(); !done)
            return cm::unexpected(done.error());
        statement->reset();
    }
    return {};
}

cm::expected<void, store::Error> write_tables(store::Database& db, AllRows const& originals)
{
    std::vector<Table> others;
    for (auto const& def : tables)
    {
        auto const there = rows_of(db, def);
        if (!there)
            return cm::unexpected(there.error());
        if (*there != originals.at(static_cast<std::size_t>(def.table)))
            others.push_back(def.table);
    }
    if (others.empty())
        return {};
    auto whole = db.begin();
    if (!whole)
        return cm::unexpected(whole.error());
    for (auto const table : others)
        if (auto const done = write_rows(db, def_of(table), originals.at(static_cast<std::size_t>(table))); !done)
            return done;
    if (auto const counted = count_a_change(db); !counted)
        return counted;
    return whole->commit();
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
    std::vector<Operation> second;
    for (auto const& def : tables)
    {
        std::vector<Column> columns;
        for (auto const key : def.keys)
            columns.push_back(integer(std::format("{}_id", key)));
        for (auto const& value : def.values)
            columns.push_back(value.real ? real(std::string{value.name}) : integer(std::string{value.name}));
        auto one = table(std::string{def.name}, std::move(columns));
        for (auto const key : def.keys)
            one.key.push_back(std::format("{}_id", key));
        second.push_back(create_table(std::move(one)));
    }
    return Schema{application_id,
        {{1, "the rules of the game, and what is changed of them",
            {create_table(table("rule", {text("rule_name", 64).primary_key(), real("original"), real("min_value"), real("max_value"), text("unit", 32), text("description")})),
                create_table(std::move(changed)),
                create_index(unique_index("changed_once_by_each", "changed", {"realm_id", "table_name", "row_key", "column_name", "author_kind", "author"})),
                create_table(table("state", {integer("id").primary_key().between(1, 1), integer("revision")})),
                Operation{Step{[](Database& db) -> cm::expected<void, Error> {
                    auto const done = db.exec("INSERT INTO state (id, revision) VALUES (1, 1)");
                    return done ? cm::expected<void, Error>{} : cm::unexpected(done.error());
                }}}}},
            {2, "what a level takes, and what a new character begins with", std::move(second)}}};
}

cm::expected<store::Database, store::Error> open_database(
    store::Place const& place, AllRows const& originals, std::string_view software, std::int64_t now)
{
    auto const* const file = std::get_if<std::filesystem::path>(&place);
    auto db = file != nullptr ? store::Database::open(*file) : store::Database::connect(std::get<store::ServerOptions>(place));
    if (!db)
        return cm::unexpected(std::move(db).error());
    if (auto migrated = store::migrate(*db, schema(), {.binary_version = software, .now = now, .backup = true}); !migrated)
        return cm::unexpected(std::move(migrated).error());
    if (auto const done = write_originals(*db); !done)
        return cm::unexpected(done.error());
    if (auto const done = write_tables(*db, originals); !done)
        return cm::unexpected(done.error());
    return std::move(*db);
}

bool makes_sense(RuleDef const& rule, How how, double value) noexcept
{
    return how == How::sets ? value >= rule.min && value <= rule.max : value >= 0 && value <= most_times;
}

Cell cell_of(Rule rule)
{
    return {std::string{rule_table}, std::string{all.at(static_cast<std::size_t>(rule)).name}, std::string{value_column}};
}

bool makes_sense(Cell const& cell, How how, double value)
{
    if (cell.table == rule_table)
    {
        auto const* const rule = find_rule(cell.row);
        return rule != nullptr && cell.column == value_column && makes_sense(*rule, how, value);
    }
    auto const* const def = find_table(cell.table);
    if (def == nullptr || !key_of(*def, cell.row))
        return false;
    if (cell.column == whole_row)
        return how == How::sets && value == 0;
    auto const column = std::ranges::find(def->values, cell.column, &ColumnDef::name);
    return column != def->values.end() && (how == How::sets ? fits(*column, value) : value >= 0 && value <= most_times);
}

cm::expected<std::vector<Change>, store::Error> changes(store::Database& db)
{
    std::vector<Change> out;
    auto const read = each(db.query("SELECT table_name, row_key, column_name, realm_id, multiplies, new_value, author_kind, author, changed_at FROM changed "
                                    "ORDER BY table_name, row_key, column_name, author_kind, multiplies, change_id"),
        [&](store::Statement& row) {
            Change one{.cell = {row.text(0), row.text(1), row.text(2)}, .realm = row.int64(3), .how = row.int64(4) != 0 ? How::multiplies : How::sets,
                .value = 0, .by = {.who = static_cast<Who>(row.int64(6)), .name = row.text(7)}, .at = row.int64(8)};
            // One that this version does not know, or that is not a number that makes sense: written by hand. As if it were not there.
            auto const value = number_of(row.text(5));
            if (!value || !makes_sense(one.cell, one.how, *value))
                return;
            one.value = *value;
            out.push_back(std::move(one));
        });
    if (!read)
        return cm::unexpected(read.error());
    return out;
}

cm::expected<AllRows, store::Error> original_rows(store::Database& db)
{
    AllRows out;
    for (auto const& def : tables)
    {
        auto rows = rows_of(db, def);
        if (!rows)
            return cm::unexpected(rows.error());
        out.at(static_cast<std::size_t>(def.table)) = std::move(*rows);
    }
    return out;
}

namespace
{

// Those that count for a realm: the same author may have something for it alone, which takes the place of what it has for all.
std::vector<Change const*> of_realm(std::vector<Change> const& changed, std::int64_t realm)
{
    std::set<std::tuple<std::string_view, std::string_view, std::string_view, Who, std::string_view>> its_own;
    auto const name = [](Change const& one) {
        return std::tuple<std::string_view, std::string_view, std::string_view, Who, std::string_view>{one.cell.table, one.cell.row, one.cell.column, one.by.who, one.by.name};
    };
    if (realm != every_realm)
        for (auto const& one : changed)
            if (one.realm == realm)
                its_own.insert(name(one));
    std::vector<Change const*> out;
    for (auto const& one : changed)
        if (one.realm == realm || (one.realm == every_realm && !its_own.contains(name(one))))
            out.push_back(&one);
    return out;
}

void apply(double& value, Change const& change)
{
    value = change.how == How::sets ? change.value : value * change.value;
}

} // namespace

Rules final_values(std::vector<Change> const& changed, std::int64_t realm)
{
    std::array<double, all.size()> values{};
    std::ranges::transform(all, values.begin(), &RuleDef::original);
    for (auto const* const one : of_realm(changed, realm))
        if (one->cell.table == rule_table)
            apply(values.at(static_cast<std::size_t>(find_rule(one->cell.row)->rule)), *one);
    Rules out;
    for (auto const& def : all)
        out.set(def.rule, std::clamp(values.at(static_cast<std::size_t>(def.rule)), def.min, def.max));
    return out;
}

Rows final_rows(Table table, AllRows const& originals, std::vector<Change> const& changed, std::int64_t realm)
{
    auto const& def = def_of(table);
    auto out = originals.at(static_cast<std::size_t>(table));
    constexpr double nothing = std::numeric_limits<double>::quiet_NaN(); // not given yet, of a row that is new
    std::set<Key> touched;
    std::set<Key> taken;
    for (auto const* const one : of_realm(changed, realm))
    {
        if (one->cell.table != def.name)
            continue;
        auto const key = *key_of(def, one->cell.row);
        if (one->cell.column == whole_row)
        {
            taken.insert(key);
            continue;
        }
        touched.insert(key);
        auto& values = out.try_emplace(key, def.values.size(), nothing).first->second;
        auto const column = std::ranges::find(def.values, one->cell.column, &ColumnDef::name) - def.values.begin();
        apply(values.at(static_cast<std::size_t>(column)), *one);
    }
    for (auto const& key : touched)
    {
        auto& values = out.at(key);
        for (std::size_t i = 0; i < values.size(); ++i)
            if (!std::isnan(values[i]))
                values[i] = std::clamp(def.values[i].real ? values[i] : std::round(values[i]), def.values[i].min, def.values[i].max);
        if (std::ranges::any_of(values, [](double value) { return std::isnan(value); }))
            out.erase(key);
    }
    for (auto const& key : taken)
        out.erase(key);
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

cm::expected<void, store::Error> change(store::Database& db, Cell const& cell, std::int64_t realm, How how, double value, Author const& by, std::int64_t now)
{
    // Taken away then written: the last one to speak is the last by its number.
    auto const done = written(db, [&]() -> cm::expected<int, store::Error> {
        if (auto const gone = db.exec("DELETE FROM changed WHERE realm_id = ?1 AND table_name = ?2 AND row_key = ?3 AND column_name = ?4 AND author_kind = ?5 AND author = ?6",
                realm, cell.table, cell.row, cell.column, by.who, by.name);
            !gone)
            return gone;
        return db.exec("INSERT INTO changed (realm_id, table_name, row_key, column_name, multiplies, new_value, author_kind, author, changed_at) "
                       "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9)",
            realm, cell.table, cell.row, cell.column, how == How::multiplies, text_of(value), by.who, by.name, now);
    });
    return done ? cm::expected<void, store::Error>{} : cm::unexpected(done.error());
}

cm::expected<int, store::Error> take_back(store::Database& db, Cell const& cell, std::int64_t realm, Who who)
{
    return written(db, [&] {
        return db.exec("DELETE FROM changed WHERE realm_id = ?1 AND table_name = ?2 AND row_key = ?3 AND column_name = ?4 AND author_kind = ?5", realm, cell.table,
            cell.row, cell.column, who);
    });
}

cm::expected<int, store::Error> take_back(store::Database& db, Author const& by)
{
    return written(db, [&] { return db.exec("DELETE FROM changed WHERE author_kind = ?1 AND author = ?2", by.who, by.name); });
}

} // namespace cm::rules
