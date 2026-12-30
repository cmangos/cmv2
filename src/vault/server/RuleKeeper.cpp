// SPDX-License-Identifier: MIT
#include "vault/server/RuleKeeper.h"

#include "rules/Game.h"

#include <cm/admin/Envelope.h>
#include <cm/admin/Generic.h>

#include <boost/asio/co_spawn.hpp>
#include <boost/asio/detached.hpp>
#include <boost/json/array.hpp>
#include <boost/json/object.hpp>

#include <cmath>
#include <format>
#include <locale>
#include <optional>
#include <sstream>
#include <utility>
#include <vector>

namespace cm::vault
{

namespace
{

namespace json = boost::json;
namespace code = admin::code;
using rules::How;

using Work = std::function<cm::expected<admin::Result, store::Error>(store::Database&)>;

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

json::object shown(rules::RuleDef const& def, std::vector<rules::Change> const& changed, std::int64_t realm)
{
    auto out = line_of(def, rules::final_values(changed, realm).of(def.rule));
    out["min"] = plain(def.min);
    out["max"] = plain(def.max);
    json::array by;
    for (auto const& one : changed)
        if (one.cell == rules::cell_of(def.rule))
        {
            json::object line{{"by", std::format("{} {}", name_of(one.by.who), one.by.name)}, {one.how == How::sets ? "sets" : "multiplies by", plain(one.value)}, {"at", one.at}};
            if (one.realm != rules::every_realm)
                line["realm"] = one.realm;
            by.push_back(std::move(line));
        }
    out["changes"] = std::move(by);
    return out;
}

cm::expected<Work, admin::ApiError> prepare(admin::CommandSpec const& command, admin::Args const& args, std::string who, std::int64_t now)
{
    auto const realm = args.integer("realm").value_or(rules::every_realm);
    if (command.name == "rule.list")
        return Work{[realm, begins = std::string{args.text("begins").value_or("")}](store::Database& db) -> cm::expected<admin::Result, store::Error> {
            auto const read = rules::read_rules(db, realm);
            if (!read)
                return cm::unexpected(read.error());
            json::array rows;
            for (auto const& def : rules::all)
                if (def.name.starts_with(begins))
                    rows.push_back(line_of(def, read->of(def.rule)));
            return admin::Result{json::object{{"rules", std::move(rows)}}};
        }};
    auto const* const def = rules::find_rule(args.required_text("name"));
    if (def == nullptr)
        return fail(code::not_found, "no such rule (cm rule list)");
    auto const show = [def, realm](store::Database& db) -> cm::expected<admin::Result, store::Error> {
        auto const changed = rules::changes(db);
        if (!changed)
            return cm::unexpected(changed.error());
        return admin::Result{shown(*def, *changed, realm)};
    };
    if (command.name == "rule.show")
        return Work{show};
    if (command.name == "rule.reset")
        return Work{[=](store::Database& db) -> cm::expected<admin::Result, store::Error> {
            if (auto const done = rules::take_back(db, rules::cell_of(def->rule), realm, rules::Who::administrator); !done)
                return cm::unexpected(done.error());
            return show(db);
        }};
    auto const value = number(args.required_text("value"));
    if (!value || !rules::makes_sense(*def, How::sets, *value))
        return fail(code::invalid_argument, std::format("value: a number from {} to {}", def->min, def->max));
    return Work{[=, value = *value, who = std::move(who)](store::Database& db) -> cm::expected<admin::Result, store::Error> {
        // Whoever the administrator, there is one value of theirs.
        if (auto const gone = rules::take_back(db, rules::cell_of(def->rule), realm, rules::Who::administrator); !gone)
            return cm::unexpected(gone.error());
        if (auto const done = rules::change(db, rules::cell_of(def->rule), realm, How::sets, value, {.who = rules::Who::administrator, .name = who}, now); !done)
            return cm::unexpected(done.error());
        return show(db);
    }};
}

} // namespace

RuleKeeper::RuleKeeper(boost::asio::io_context& io, store::Database db, std::function<std::int64_t()> now) : m_io(io), m_now(std::move(now)), m_db(std::move(db)) {}

cm::expected<std::unique_ptr<RuleKeeper>, std::string> RuleKeeper::open(
    boost::asio::io_context& io, std::filesystem::path const& data_dir, std::string const& software, std::function<std::int64_t()> now)
{
    auto db = rules::open_database(data_dir / rules::file_name, rules::the_originals(), software, now());
    if (!db)
        return cm::unexpected(store::describe(db.error()));
    return std::unique_ptr<RuleKeeper>{new RuleKeeper(io, std::move(*db), std::move(now))};
}

void RuleKeeper::run(admin::CommandSpec const& command, admin::Args const& args, admin::Caller const& caller, admin::Dispatcher::Done done)
{
    auto work = prepare(command, args, caller.name.substr(0, 64), m_now());
    if (!work)
        return done(cm::unexpected(work.error()));
    boost::asio::co_spawn(
        m_io,
        [this, work = std::move(*work), done = std::move(done)]() mutable -> boost::asio::awaitable<void> {
            auto result = co_await m_db.run(std::move(work));
            done(result ? std::move(*result) : cm::unexpected(admin::from_store(result.error())));
        },
        boost::asio::detached);
}

} // namespace cm::vault
