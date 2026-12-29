// SPDX-License-Identifier: MIT
#include "vault/api/Commands.h"

#include "vault/db/Leases.h"

#include <cm/admin/Generic.h>
#include <cm/link/Limits.h>

#include <boost/json/array.hpp>
#include <boost/json/object.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <format>
#include <string>

namespace cm::vault::api
{

namespace
{

namespace json = boost::json;
namespace code = admin::code;
using admin::ArgSpec;
using admin::ArgType;
using admin::CommandSpec;
using admin::Result;

constexpr std::size_t name_length = 64; // more than any name: a longer one is refused as a name, not as an argument
constexpr ArgSpec realm{.name = "realm", .type = ArgType::integer, .help = "the number of the realm (needed when there are several)",
    .min = link::limits::min_realm_id, .max = link::limits::max_realm_id};
constexpr ArgSpec who{.name = "character", .type = ArgType::text, .help = "its name, or its number", .required = true, .positional = true,
    .max_length = name_length};
constexpr ArgSpec name{.name = "name", .type = ArgType::text, .help = "the name", .required = true, .positional = true,
    .max_length = name_length};

constexpr std::array list_args{
    ArgSpec{.name = "begins", .type = ArgType::text, .help = "the beginning of the name", .positional = true, .max_length = name_length},
    ArgSpec{.name = "account", .type = ArgType::integer, .help = "of this account only (its number)", .min = 1, .max = 4294967295},
    ArgSpec{.name = "deleted", .type = ArgType::boolean, .help = "the deleted ones instead"},
    ArgSpec{.name = "limit", .type = ArgType::integer, .help = "at most this many (default 100)", .min = 1, .max = 10000}, realm};
constexpr std::array who_args{who, realm};
constexpr std::array rename_args{who,
    ArgSpec{.name = "name", .type = ArgType::text, .help = "its new name", .required = true, .positional = true, .max_length = name_length},
    realm};
constexpr std::array restore_args{
    ArgSpec{.name = "number", .type = ArgType::integer, .help = "its number (cm char list --deleted)", .required = true, .positional = true,
        .min = 1, .max = link::limits::max_character},
    ArgSpec{.name = "name", .type = ArgType::text, .help = "another name, when its own was taken meanwhile", .positional = true,
        .max_length = name_length},
    realm};
constexpr std::array name_args{name, realm};
constexpr std::array realm_args{realm};

constexpr std::array<CommandSpec, 10> own{{
    {"char.list", "list the characters of a realm", list_args, false},
    {"char.show", "show a character", who_args, false},
    {"char.rename", "give a character another name", rename_args, true},
    {"char.ask_name", "its player gives it another name before it enters the world again", who_args, true},
    {"char.delete", "delete a character (it can be given back)", who_args, true},
    {"char.restore", "give a deleted character back", restore_args, true},
    {"char.resume", "let a character that was set aside be played again", who_args, true},
    {"char.reserve", "keep a name from being taken", name_args, true},
    {"char.release", "let a reserved name be taken again", name_args, true},
    {"char.reserved", "list the reserved names", realm_args, false},
}};
constexpr auto table = admin::with_generic_commands(own);

cm::unexpected<admin::ApiError> fail(std::string_view what, std::string message)
{
    return cm::unexpected(admin::make_error(what, std::move(message)));
}

cm::unexpected<admin::ApiError> fail(Refusal const& refusal)
{
    using Why = Refusal::Why;
    using link::msg::NameProblem;
    switch (refusal.why)
    {
    case Why::database: return cm::unexpected(admin::from_store(refusal.error));
    case Why::no_such_realm: return fail(code::not_found, "no such realm here");
    case Why::not_found: return fail(code::not_found, "no such character on this realm");
    case Why::name_taken: return fail(code::conflict, "this name is taken on this realm");
    case Why::name_reserved: return fail(code::conflict, "this name is reserved on this realm");
    case Why::too_many: return fail(code::conflict, "the account has all the characters it may have on this realm");
    case Why::not_deleted: return fail(code::conflict, "this character is not deleted");
    case Why::in_play: return fail(code::conflict, "this character is in the world: once its player has left it");
    case Why::not_owner: return fail(code::conflict, "this character is of another account");
    case Why::not_asked: return fail(code::conflict, "this character was not asked for another name");
    case Why::not_aside: return fail(code::conflict, "this character can be played already");
    case Why::name_invalid: break;
    }
    switch (refusal.problem)
    {
    case NameProblem::too_short: return fail(code::invalid_argument, "name: too short");
    case NameProblem::too_long: return fail(code::invalid_argument, "name: 12 characters at most");
    case NameProblem::mixed_alphabets: return fail(code::invalid_argument, "name: letters of one alphabet only");
    default: return fail(code::invalid_argument, "name: letters only");
    }
}

json::object to_json(Character const& c)
{
    json::object out{{"id", c.id}, {"realm", c.realm}, {"account", c.account}, {"name", c.name}, {"level", c.level},
        {"race", c.looks.race}, {"class", c.looks.class_id}, {"gender", c.looks.gender == 0 ? "male" : "female"}, {"xp", c.xp},
        {"money", c.money}, {"health", c.health}, {"played", c.played}, {"map", c.place.at.map}, {"zone", c.place.zone},
        {"position", std::format("{:.2f} {:.2f} {:.2f}", c.place.at.x, c.place.at.y, c.place.at.z)}, {"created_at", c.created_at}};
    if (c.deleted_at)
        out["deleted_at"] = *c.deleted_at;
    out["in_world"] = c.held_by != 0;
    if (c.must_rename)
        out["must_rename"] = true;
    if (c.held_by != 0)
        out["map_process"] = to_db(c.held_by);
    if (c.set_aside)
        out["set_aside"] = *c.set_aside;
    return out;
}

// By its number when it is one (no name holds a digit), by its name otherwise.
cm::expected<Character, Refusal> find(store::Database& db, std::int64_t on, std::string const& text)
{
    std::int64_t number = 0;
    auto const [end, error] = std::from_chars(text.data(), text.data() + text.size(), number);
    if (error == std::errc{} && end == text.data() + text.size())
        return find_character(db, on, number);
    return find_character(db, on, std::string_view{text});
}

} // namespace

std::span<const CommandSpec> store_commands() noexcept
{
    return table;
}

cm::expected<Work, admin::ApiError> prepare(
    CommandSpec const& command, admin::Args const& args, std::int64_t on, CreationRules const& rules, std::int64_t now)
{
    auto const text = [&](std::string_view key) { return std::string{args.text(key).value_or("")}; };
    auto const verb = command.name;
    if (verb == "char.list")
        return Work{[on, begins = text("begins"), account = args.integer("account"), deleted = args.boolean("deleted").value_or(false),
                        limit = args.integer("limit").value_or(100)](store::Database& db, News&) -> Result {
            // One more than asked tells whether there are others.
            auto found = search_characters(db, on, begins, account, deleted, limit + 1);
            if (!found)
                return cm::unexpected(admin::from_store(found.error()));
            bool const more = std::ssize(*found) > limit;
            if (more)
                found->pop_back();
            json::array rows;
            for (auto const& one : *found)
                rows.push_back(to_json(one));
            return json::object{{"characters", std::move(rows)}, {"more", more}};
        }};
    if (verb == "char.show")
        return Work{[on, wanted = text("character")](store::Database& db, News&) -> Result {
            auto const found = find(db, on, wanted);
            if (!found)
                return fail(found.error());
            return to_json(*found);
        }};
    if (verb == "char.rename")
        return Work{[on, wanted = text("character"), to = text("name"), naming = rules.naming](store::Database& db, News& news) -> Result {
            auto const found = find(db, on, wanted);
            if (!found)
                return fail(found.error());
            auto const done = rename_character(db, news, on, found->id, to, naming);
            if (!done)
                return fail(done.error());
            return json::object{{"id", found->id}, {"name", *done}, {"before", found->name}};
        }};
    if (verb == "char.ask_name")
        return Work{[on, wanted = text("character")](store::Database& db, News&) -> Result {
            auto const found = find(db, on, wanted);
            if (!found)
                return fail(found.error());
            auto const asked = ask_for_a_name(db, on, found->id);
            if (!asked)
                return fail(asked.error());
            return json::object{{"id", found->id}, {"name", found->name}, {"must_rename", true}, {"already", !*asked}, {"in_world", found->held_by != 0}};
        }};
    if (verb == "char.delete")
        return Work{[on, wanted = text("character"), now](store::Database& db, News& news) -> Result {
            auto const found = find(db, on, wanted);
            if (!found)
                return fail(found.error());
            if (auto const done = delete_character(db, news, on, found->id, now); !done)
                return fail(done.error());
            return json::object{{"id", found->id}, {"account", found->account}, {"name", found->name}, {"deleted_at", now},
                {"to_restore", std::format("cm char restore {} --realm {}", found->id, on)}};
        }};
    if (verb == "char.restore")
        return Work{[on, id = args.required_integer("number"), to = text("name"), rules](store::Database& db, News&) -> Result {
            auto const done = restore_character(db, on, id, rules, to.empty() ? std::nullopt : std::optional<std::string_view>{to});
            if (!done)
                return fail(done.error());
            return to_json(*done);
        }};
    if (verb == "char.resume")
        return Work{[on, wanted = text("character")](store::Database& db, News&) -> Result {
            auto const found = find(db, on, wanted);
            if (!found)
                return fail(found.error());
            auto const done = put_back(db, on, found->id);
            if (!done)
                return fail(done.error());
            return json::object{{"id", found->id}, {"name", found->name}, {"was_set_aside", done->set_aside.value_or("")}};
        }};
    if (verb == "char.reserve")
        return Work{[on, wanted = text("name"), now](store::Database& db, News&) -> Result {
            auto const done = reserve_name(db, on, wanted, now);
            if (!done)
                return fail(done.error());
            return json::object{{"name", wanted}, {"reserved", true}, {"already", !*done}};
        }};
    if (verb == "char.release")
        return Work{[on, wanted = text("name")](store::Database& db, News&) -> Result {
            auto const done = release_name(db, on, wanted);
            if (!done)
                return cm::unexpected(admin::from_store(done.error()));
            if (!*done)
                return fail(code::not_found, "this name is not reserved on this realm");
            return json::object{{"name", wanted}, {"reserved", false}};
        }};
    if (verb == "char.reserved")
        return Work{[on](store::Database& db, News&) -> Result {
            auto const found = reserved_names(db, on);
            if (!found)
                return cm::unexpected(admin::from_store(found.error()));
            json::array names;
            for (auto const& one : *found)
                names.emplace_back(one);
            return json::object{{"names", std::move(names)}};
        }};
    return fail(code::internal, std::format("no work for {}", verb));
}

} // namespace cm::vault::api
