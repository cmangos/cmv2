// SPDX-License-Identifier: MIT
#include "login/api/Rules.h"

#include "login/db/Image.h"
#include "rules/Database.h"

#include <cm/admin/Envelope.h>
#include <cm/admin/Generic.h>

#include <boost/json/array.hpp>
#include <boost/json/object.hpp>

#include <cmath>
#include <format>
#include <locale>
#include <optional>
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
    return {{"name", def.name}, {"value", plain(value)}, {"original", plain(def.original)}, {"unit", def.unit}, {"description", def.description}};
}

// Who wants it otherwise, for all the realms and for each: in the order they are applied.
json::array changes_of(rules::RuleDef const& def, std::vector<rules::Change> const& changed)
{
    json::array by;
    for (auto const& one : changed)
        if (one.cell == rules::cell_of(def.rule))
        {
            json::object line{{"by", std::format("{} {}", name_of(one.by.who), one.by.name)}, {one.how == How::sets ? "sets" : "multiplies by", plain(one.value)}, {"at", one.at}};
            if (one.realm != rules::every_realm)
                line["realm"] = one.realm;
            by.push_back(std::move(line));
        }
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

} // namespace

cm::expected<std::function<Result(store::Database&)>, admin::ApiError> prepare_rule(
    admin::CommandSpec const& command, admin::Args const& args, std::string who, RealmFinder realm_of, std::int64_t now)
{
    // Of the realm that is named; without one, all of them.
    auto const realm = [name = std::string{args.text("realm").value_or("")}, realm_of = std::move(realm_of)](store::Database& db) -> cm::expected<std::int64_t, admin::ApiError> {
        return name.empty() ? cm::expected<std::int64_t, admin::ApiError>{rules::every_realm} : realm_of(db, name);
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
