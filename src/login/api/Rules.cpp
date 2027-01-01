// SPDX-License-Identifier: MIT
#include "login/api/Rules.h"

#include "login/db/Image.h"
#include "rules/Database.h"
#include "rules/Game.h"

#include <cm/admin/Envelope.h>
#include <cm/admin/Generic.h>
#include <cm/link/Limits.h>

#include <boost/json/array.hpp>
#include <boost/json/object.hpp>
#include <boost/json/serialize.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <iterator>
#include <locale>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <sstream>
#include <utility>
#include <vector>

namespace cm::login::api
{

namespace
{

namespace json = boost::json;
namespace code = admin::code;
using rules::How;

using admin::Result;
cm::unexpected<admin::ApiError> fail(std::string_view what, std::string message)
{
    return cm::unexpected(admin::make_error(what, std::move(message)));
}

std::optional<double> number(std::string_view text)
{
    std::istringstream in{std::string{text}}; // from_chars has no reals everywhere
    in.imbue(std::locale::classic());
    double value = 0;
    in >> std::noskipws >> value;
    if (in.fail() || in.peek() != std::istringstream::traits_type::eof() || !std::isfinite(value))
        return std::nullopt;
    return value;
}

std::string_view name_of(rules::Who who)
{
    switch (who)
    {
    case rules::Who::mod: return "mod";
    case rules::Who::administrator: return "administrator";
    case rules::Who::event: return "event";
    }
    return "?";
}

// 50, not 5E1.
json::value plain(double value)
{
    if (std::floor(value) == value && std::abs(value) < 1e15)
        return static_cast<std::int64_t>(value);
    return json::value(std::format("{}", value));
}

json::object line_of(rules::RuleDef const& def, double value)
{
    return {{"name", def.name}, {"value", plain(value)}, {"original", plain(def.original)}, {"unit", def.unit}, {"level", rules::name_of(def.level)}, {"description", def.description}};
}

json::object change_line(rules::Change const& one)
{
    json::object line{{"by", std::format("{} {}", name_of(one.by.who), one.by.name)}, {one.how == How::sets ? "sets" : "multiplies by", plain(one.value)}, {"at", one.at}};
    if (one.realm != rules::every_realm)
        line["realm"] = one.realm;
    return line;
}

// Who wants it otherwise, for all the realms and for each: in the order they are applied.
json::array changes_of(rules::RuleDef const& def, std::vector<rules::Change> const& changed)
{
    json::array by;
    for (auto const& one : changed)
        if (one.cell == rules::cell_of(def.rule))
            by.push_back(change_line(one));
    return by;
}

// With its bounds, and who changed it.
json::object shown(rules::RuleDef const& def, std::vector<rules::Change> const& changed, double value)
{
    auto out = line_of(def, value);
    out["min"] = plain(def.min);
    out["max"] = plain(def.max);
    out["changes"] = changes_of(def, changed);
    return out;
}

// --- The rules that are tables ---

using rules::ColumnDef;
using rules::Key;
using rules::TableDef;
using Changes = std::vector<rules::Change>;

constexpr std::size_t most_in_an_answer = std::size_t{1} << 20U; // of the bytes of the rows: the rest is asked for next. The page takes four times that
constexpr std::int64_t rows_by_default = 100;

// Beside the columns of a table, what the line of a row says.
constexpr std::array<std::string_view, 7> said_of_a_row{"row", "state", "missing", "changed", "original", "by", "changes"};
static_assert(std::ranges::none_of(rules::tables, [](TableDef const& def) {
    return std::ranges::any_of(def.values, [](ColumnDef const& column) { return std::ranges::find(said_of_a_row, column.name) != said_of_a_row.end(); });
}));

// Those of the originals are kept in fewer digits than ours: -8949.95, not -8949.9501953125.
json::value plain(ColumnDef const& column, double value)
{
    auto const small = static_cast<float>(value);
    return column.real && double{small} == value && std::floor(value) != value ? json::value(std::format("{}", small)) : plain(value);
}

template <class List, class Name>
std::string listed(List const& list, Name const& name)
{
    std::string out;
    for (auto const& one : list)
        out += std::format("{}{}", out.empty() ? "" : ", ", name(one));
    return out;
}

ColumnDef const* find_column(TableDef const& def, std::string_view name)
{
    auto const at = std::ranges::find(def.values, name, &ColumnDef::name);
    return at == def.values.end() ? nullptr : &*at;
}

rules::Rows const& originals_of(TableDef const& def)
{
    return rules::the_originals().at(static_cast<std::size_t>(def.table));
}

cm::expected<TableDef const*, admin::ApiError> table_named(std::string_view name)
{
    auto const* const def = rules::find_table(name);
    if (def == nullptr)
        return fail(code::not_found, "no such table (cm rule tables)");
    return def;
}

cm::unexpected<admin::ApiError> no_such_column(TableDef const& def)
{
    return fail(code::not_found, std::format("no such column in {}: {}", def.name, listed(def.values, [](auto const& one) { return one.name; })));
}

// Its row, whether it is in the original or not: a new one is for a race, a class and a level that the original has, on a button that its client has.
cm::expected<Key, admin::ApiError> key_named(TableDef const& def, std::string_view text)
{
    auto const key = rules::key_of(def, text);
    if (!key)
        return fail(code::invalid_argument, std::format("row: {}, as 1/10", listed(def.keys, [&](auto const& one) { return one; })));
    auto const& originals = originals_of(def);
    if (originals.contains(*key))
        return *key;
    if (key->front() > static_cast<std::int64_t>(link::last_expansion))
        return fail(code::not_found, "row: its game is 0 (1.12.1), 1 (2.4.3) or 2 (3.3.5a)");
    constexpr std::array<std::int64_t, 3> buttons{120, 132, 144};
    for (std::size_t i = 1; i < def.keys.size(); ++i)
    {
        auto const what = def.keys[i];
        auto const value = key->at(i);
        if (what == "button" && value >= buttons.at(static_cast<std::size_t>(key->front())))
            return fail(code::not_found, std::format("row: the bars of that game have the buttons 0 to {}", buttons.at(static_cast<std::size_t>(key->front())) - 1));
        if (what != "race" && what != "class" && what != "level")
            continue;
        std::set<std::int64_t> there;
        for (auto const& [other, values] : originals)
            if (other.front() == key->front())
                there.insert(other.at(i));
        if (!there.empty() && !there.contains(value))
            return fail(code::not_found, std::format("row: no {} {} in {} for that game: {} to {}", what, value, def.name, *there.begin(), *there.rbegin()));
    }
    return *key;
}

// A table for a realm, or for all of them; who wants it otherwise.
struct Shown
{
    TableDef const* def;
    std::int64_t realm;
    rules::Rows rows;                                 // in force
    std::map<Key, std::vector<rules::Change const*>> changes; // those it is asked about: of this realm and of all, or whoever's
};

Shown shown_of(TableDef const& def, Changes const& changed, std::int64_t realm)
{
    Shown out{.def = &def, .realm = realm, .rows = rules::final_rows(def.table, rules::the_originals(), changed, realm), .changes = {}};
    for (auto const& one : changed)
        if (one.cell.table == def.name && (realm == rules::every_realm || one.realm == realm || one.realm == rules::every_realm))
            if (auto const key = rules::key_of(def, one.cell.row))
                out.changes[*key].push_back(&one);
    return out;
}

// What is not given yet of a row that is new.
json::array missing_of(Shown const& in, std::vector<rules::Change const*> const& changes)
{
    json::array out;
    for (auto const& column : in.def->values)
        if (std::ranges::none_of(changes, [&](auto const* one) {
                return one->cell.column == column.name && one->how == How::sets && (one->realm == in.realm || one->realm == rules::every_realm);
            }))
            out.emplace_back(column.name);
    return out;
}

json::object line_of(Shown const& in, Key const& key)
{
    auto const& def = *in.def;
    json::object out{{"row", rules::text_of(def, key)}};
    auto const now = in.rows.find(key);
    auto const original = originals_of(def).find(key);
    bool const is_there = now != in.rows.end();
    bool const was_there = original != originals_of(def).end();
    for (std::size_t i = 0; i < def.values.size(); ++i)
        out[def.values[i].name] = is_there ? plain(def.values[i], now->second[i]) : json::value(nullptr);
    auto const touched = in.changes.find(key);
    if (touched == in.changes.end())
    {
        if (!is_there)
            out["state"] = "not there";
        return out;
    }
    auto const& changes = touched->second;
    if (is_there && !was_there)
        out["state"] = "new";
    else if (!is_there && std::ranges::any_of(changes, [&](auto const* one) {
                 return one->cell.column == rules::whole_row && (one->realm == in.realm || one->realm == rules::every_realm);
             }))
        out["state"] = "taken out";
    else if (!is_there)
    {
        out["state"] = "incomplete"; // it is not there until the last of its values is given
        out["missing"] = missing_of(in, changes);
    }
    if (was_there)
    {
        json::array values;
        json::array others;
        for (std::size_t i = 0; i < def.values.size(); ++i)
        {
            values.push_back(plain(def.values[i], original->second[i]));
            if (is_there && now->second[i] != original->second[i])
                others.emplace_back(def.values[i].name);
        }
        out["changed"] = std::move(others);
        out["original"] = std::move(values); // in the order of the columns
    }
    json::array by;
    json::array lines;
    for (auto const* const one : changes)
    {
        auto line = change_line(*one);
        if (std::ranges::find(by, line.at("by")) == by.end())
            by.push_back(line.at("by"));
        line["column"] = one->cell.column;
        lines.push_back(std::move(line));
    }
    out["by"] = std::move(by);
    out["changes"] = std::move(lines);
    return out;
}

json::object line_of(TableDef const& def, Changes const& changed, std::int64_t realm)
{
    json::array columns;
    json::array bounds;
    for (auto const& one : def.values)
    {
        columns.emplace_back(one.name);
        bounds.push_back(json::object{{"name", one.name}, {"min", plain(one.min)}, {"max", plain(one.max)}, {"whole", !one.real}});
    }
    auto const own = std::ranges::count_if(changed, [&](auto const& one) { return one.cell.table == def.name && one.realm == realm; });
    return {{"name", def.name}, {"rows", std::ssize(rules::final_rows(def.table, rules::the_originals(), changed, realm))}, {"changes", own},
        {"keys", json::array(def.keys.begin(), def.keys.end())}, {"columns", std::move(columns)}, {"bounds", std::move(bounds)}};
}

struct Wanted // of rule.rows
{
    std::optional<std::int64_t> game;
    std::string row; // it, or the beginning of its keys
    bool changed = false;
    std::int64_t limit = rows_by_default;
    std::int64_t offset = 0;
};

Result rows_of(TableDef const& def, Changes const& changed, std::int64_t realm, Wanted const& wanted)
{
    auto const in = shown_of(def, changed, realm);
    std::set<Key> keys;
    auto const add = [&](Key const& key) {
        auto const text = rules::text_of(def, key);
        if ((!wanted.game || key.front() == *wanted.game) && (wanted.row.empty() || text == wanted.row || text.starts_with(wanted.row + '/')))
            keys.insert(key);
    };
    if (!wanted.changed)
        for (auto const& [key, values] : in.rows)
            add(key);
    for (auto const& [key, changes] : in.changes) // one that is taken out, or not whole yet, is shown too
        add(key);
    if (keys.empty() && !wanted.row.empty() && !wanted.changed)
        return fail(code::not_found, std::format("no such row in {}: {}", def.name, listed(def.keys, [](auto const& one) { return one; })));
    json::array rows;
    std::size_t bytes = 0;
    auto at = std::min<std::int64_t>(wanted.offset, std::ssize(keys));
    for (auto const& key : keys | std::views::drop(at))
    {
        if (std::ssize(rows) >= wanted.limit)
            break;
        auto line = line_of(in, key);
        bytes += json::serialize(line).size();
        if (bytes > most_in_an_answer && !rows.empty())
            break;
        rows.push_back(std::move(line));
        ++at;
    }
    json::object out{{"table", def.name}, {"total", std::ssize(keys)}, {"rows", std::move(rows)}};
    if (at < std::ssize(keys))
        out["next"] = at; // the offset of the rest
    return out;
}

// A row that is taken out may leave its game without what it cannot do without: a level that takes nothing, a class that is nothing at one.
cm::expected<void, admin::ApiError> can_do_without(Changes changed, rules::Cell const& cell, std::int64_t realm, std::int64_t game)
{
    changed.push_back({.cell = cell, .realm = realm, .how = How::sets, .value = 0, .by = {}, .at = 0});
    std::set<std::int64_t> realms{realm};
    if (realm == rules::every_realm)
        for (auto const& one : changed)
            realms.insert(one.realm);
    for (auto const of : realms)
        if (auto const made = rules::game_of(rules::the_originals(), changed, of, static_cast<link::Expansion>(game)); !made.base)
            return fail(code::conflict, std::format("the game cannot do without that row: {}", made.base.error()));
    return {};
}

// What is told of a realm has a limit: past it, its map would be told nothing any more.
bool has_room(Changes const& changed, std::int64_t realm)
{
    std::map<std::int64_t, std::size_t> own;
    for (auto const& one : changed)
        ++own[one.realm];
    auto const for_all = own[rules::every_realm];
    own[rules::every_realm] = 0;
    auto const most = realm == rules::every_realm ? std::ranges::max(own | std::views::values) : own[realm];
    return for_all + most < link::limits::rule_changes;
}

using Handler = std::function<Result(store::Database&)>;

template <class Work>
Handler with_changes(RealmFinder realm_of, std::string name, Work work)
{
    return [realm_of = std::move(realm_of), name = std::move(name), work = std::move(work)](store::Database& db) -> Result {
        auto const realm = name.empty() ? cm::expected<RealmFound, admin::ApiError>{RealmFound{.id = rules::every_realm, .game = std::nullopt}} : realm_of(db, name);
        if (!realm)
            return cm::unexpected(realm.error());
        auto const changed = rules::changes(db);
        if (!changed)
            return cm::unexpected(admin::from_store(changed.error()));
        return work(db, *realm, *changed);
    };
}

Result one_row(store::Database& db, TableDef const& def, Key const& key, std::int64_t realm)
{
    auto const changed = rules::changes(db);
    if (!changed)
        return cm::unexpected(admin::from_store(changed.error()));
    json::object out{{"table", def.name}};
    for (auto const& member : line_of(shown_of(def, *changed, realm), key))
        out.insert(member);
    return out;
}

cm::expected<Handler, admin::ApiError> prepare_table(
    admin::CommandSpec const& command, admin::Args const& args, std::string who, RealmFinder realm_of, std::int64_t now)
{
    std::string realm{args.text("realm").value_or("")};
    if (command.name == "rule.tables")
        return with_changes(std::move(realm_of), std::move(realm), [](store::Database&, RealmFound const& of, Changes const& changed) -> Result {
            json::array out;
            for (auto const& def : rules::tables)
                out.push_back(line_of(def, changed, of.id));
            return json::object{{"tables", std::move(out)}};
        });
    auto const found = table_named(args.required_text("table"));
    if (!found)
        return cm::unexpected(found.error());
    auto const& def = **found;
    if (command.name == "rule.rows")
    {
        Wanted wanted{.game = args.integer("version"), .row = std::string{args.text("row").value_or("")}, .changed = args.boolean("changed").value_or(false),
            .limit = args.integer("limit").value_or(rows_by_default), .offset = args.integer("offset").value_or(0)};
        return with_changes(std::move(realm_of), std::move(realm), [&def, wanted = std::move(wanted)](store::Database&, RealmFound const& of, Changes const& changed) -> Result {
            auto its = wanted;
            if (!its.game)
                its.game = of.game; // a realm plays one of them
            return rows_of(def, changed, of.id, its);
        });
    }
    auto const key = key_named(def, args.required_text("row"));
    if (!key)
        return cm::unexpected(key.error());
    auto const name = args.text("column");
    bool const is_whole = !name || *name == rules::whole_row;
    auto const* const column = is_whole ? nullptr : find_column(def, *name);
    if (!is_whole && column == nullptr)
        return no_such_column(def);
    rules::Cell const cell{.table = std::string{def.name}, .row = rules::text_of(def, *key), .column = std::string{name.value_or("")}}; // 1/010 is 1/10
    if (command.name == "rule.cell.reset")
        return with_changes(std::move(realm_of), std::move(realm), [&def, key = *key, cell](store::Database& db, RealmFound const& of, Changes const& changed) -> Result {
            for (auto const& one : changed)
                if (one.cell.table == cell.table && one.cell.row == cell.row && (cell.column.empty() || one.cell.column == cell.column) && one.realm == of.id &&
                    one.by.who == rules::Who::administrator)
                    if (auto const gone = rules::take_back(db, one.cell, of.id, rules::Who::administrator); !gone)
                        return cm::unexpected(admin::from_store(gone.error()));
            db::note_rules();
            return one_row(db, def, key, of.id);
        });
    auto const value = number(args.required_text("value"));
    if (!value || !rules::makes_sense(cell, How::sets, *value))
        return fail(code::invalid_argument, is_whole ? std::string{"value: 0, which takes the row out"}
                                                     : std::format("value: a {}number from {} to {}", column->real ? "" : "whole ", column->min, column->max));
    return with_changes(std::move(realm_of), std::move(realm),
        [&def, key = *key, cell, value = *value, is_whole, who = std::move(who), now](store::Database& db, RealmFound const& of, Changes const& changed) -> Result {
            if (of.game && *of.game != key.front())
                return fail(code::invalid_argument, std::format("row: that realm is of the game {}: {}/...", *of.game, *of.game));
            if (is_whole)
            {
                if (!rules::final_rows(def.table, rules::the_originals(), changed, of.id).contains(key))
                    return fail(code::not_found, std::format("no such row in {}: nothing to take out", def.name));
                if (auto const can = can_do_without(changed, cell, of.id, key.front()); !can)
                    return cm::unexpected(can.error());
            }
            // Whoever the administrator, there is one value of theirs.
            auto const gone = rules::take_back(db, cell, of.id, rules::Who::administrator);
            if (!gone)
                return cm::unexpected(admin::from_store(gone.error()));
            if (*gone == 0 && !has_room(changed, of.id))
                return fail(code::conflict, std::format("a realm has at most {} changes of its rules", link::limits::rule_changes));
            if (auto const done = rules::change(db, cell, of.id, How::sets, value, {.who = rules::Who::administrator, .name = who}, now); !done)
                return cm::unexpected(admin::from_store(done.error()));
            db::note_rules();
            return one_row(db, def, key, of.id);
        });
}

} // namespace

cm::expected<std::function<Result(store::Database&)>, admin::ApiError> prepare_rule(
    admin::CommandSpec const& command, admin::Args const& args, std::string who, RealmFinder realm_of, std::int64_t now)
{
    if (command.name == "rule.tables" || command.name == "rule.rows" || command.name.starts_with("rule.cell."))
        return prepare_table(command, args, std::move(who), std::move(realm_of), now);
    // Of the realm that is named; without one, all of them.
    auto const realm = [name = std::string{args.text("realm").value_or("")}, realm_of = std::move(realm_of)](store::Database& db) -> cm::expected<std::int64_t, admin::ApiError> {
        if (name.empty())
            return rules::every_realm;
        auto const found = realm_of(db, name);
        return found ? cm::expected<std::int64_t, admin::ApiError>{found->id} : cm::unexpected(found.error());
    };
    if (command.name == "rule.list")
        return [realm, begins = std::string{args.text("begins").value_or("")}, details = args.boolean("details").value_or(false)](store::Database& db) -> Result {
            auto const of = realm(db);
            if (!of)
                return cm::unexpected(of.error());
            auto const changed = rules::changes(db);
            if (!changed)
                return cm::unexpected(admin::from_store(changed.error()));
            auto const values = rules::final_values(*changed, *of);
            json::array rows;
            for (auto const& def : rules::all)
                if (def.name.starts_with(begins))
                    rows.push_back(details ? shown(def, *changed, values.of(def.rule)) : line_of(def, values.of(def.rule)));
            return json::object{{"rules", std::move(rows)}};
        };
    auto const* const def = rules::find_rule(args.required_text("name"));
    if (def == nullptr)
        return fail(code::not_found, "no such rule (cm rule list)");
    auto const show = [def](store::Database& db, std::int64_t of) -> Result {
        auto const changed = rules::changes(db);
        if (!changed)
            return cm::unexpected(admin::from_store(changed.error()));
        return shown(*def, *changed, rules::final_values(*changed, of).of(def->rule));
    };
    if (command.name == "rule.show")
        return [realm, show](store::Database& db) -> Result {
            auto const of = realm(db);
            return of ? show(db, *of) : cm::unexpected(of.error());
        };
    std::optional<double> value; // nothing: the original again
    if (command.name == "rule.set")
    {
        value = number(args.required_text("value"));
        if (!value || !rules::makes_sense(*def, How::sets, *value))
            return fail(code::invalid_argument, std::format("value: a number from {} to {}", def->min, def->max));
    }
    return [=, who = std::move(who)](store::Database& db) -> Result {
        auto const of = realm(db);
        if (!of)
            return cm::unexpected(of.error());
        // Whoever the administrator, there is one value of theirs.
        if (auto const gone = rules::take_back(db, rules::cell_of(def->rule), *of, rules::Who::administrator); !gone)
            return cm::unexpected(admin::from_store(gone.error()));
        if (value)
            if (auto const done = rules::change(db, rules::cell_of(def->rule), *of, How::sets, *value, {.who = rules::Who::administrator, .name = who}, now); !done)
                return cm::unexpected(admin::from_store(done.error()));
        db::note_rules();
        return show(db, *of);
    };
}

} // namespace cm::login::api
