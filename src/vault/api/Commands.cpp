// SPDX-License-Identifier: MIT
#include "vault/api/Commands.h"

#include "vault/db/Guilds.h"
#include "vault/db/Leases.h"
#include "vault/db/Tickets.h"

#include <cm/admin/Generic.h>
#include <cm/link/Limits.h>

#include <boost/json/array.hpp>
#include <boost/json/object.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <format>
#include <functional>
#include <string>

namespace cm::vault::api
{

namespace
{

namespace json = boost::json;
namespace code = admin::code;
namespace msg = link::msg;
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
constexpr std::array erase_args{
    ArgSpec{.name = "number", .type = ArgType::integer, .help = "its number (cm char list --deleted)", .required = true, .positional = true,
        .min = 1, .max = link::limits::max_character},
    admin::confirmation, realm};
constexpr std::array name_args{name, realm};
constexpr std::array realm_args{realm};

constexpr std::size_t guild_length = std::size_t{4} * guild_text::name;
constexpr ArgSpec which{.name = "guild", .type = ArgType::text, .help = "its name, or its number", .required = true, .positional = true,
    .max_length = guild_length};
constexpr std::array guild_args{which, realm};
constexpr std::array guild_list_args{
    ArgSpec{.name = "limit", .type = ArgType::integer, .help = "at most this many (default 100)", .min = 1, .max = 10000}, realm};
constexpr std::array guild_create_args{
    ArgSpec{.name = "guild", .type = ArgType::text, .help = "its name, 24 letters at most", .required = true, .positional = true,
        .max_length = guild_length},
    ArgSpec{.name = "leader", .type = ArgType::text, .help = "the character who leads it: its name, or its number", .required = true,
        .positional = true, .max_length = name_length},
    realm};

constexpr ArgSpec ticket{.name = "number", .type = ArgType::integer, .help = "its number (cm ticket list)", .required = true, .positional = true, .min = 1,
    .max = 4294967295};
constexpr std::array ticket_args{ticket, realm};
constexpr std::array ticket_list_args{ArgSpec{.name = "all", .type = ArgType::boolean, .help = "those that are over too"},
    ArgSpec{.name = "limit", .type = ArgType::integer, .help = "at most this many (default 100)", .min = 1, .max = 10000}, realm};
constexpr std::array ticket_close_args{ticket,
    ArgSpec{.name = "answer", .type = ArgType::text, .help = "what its player reads, at once or when he comes back", .positional = true,
        .max_length = msg::max_ticket_answer},
    realm};
constexpr std::array ticket_assign_args{ticket,
    ArgSpec{.name = "account", .type = ArgType::integer, .help = "the number of a game master's account; 0: nobody", .required = true, .positional = true, .min = 0,
        .max = 4294967295},
    realm};
constexpr std::array ticket_note_args{ticket,
    ArgSpec{.name = "text", .type = ArgType::text, .help = "a line, for the game masters alone", .required = true, .positional = true, .max_length = 1000}, realm};

constexpr ArgSpec rule_name{.name = "name", .type = ArgType::text, .help = "its name (cm rule list)", .required = true, .positional = true, .max_length = 64};
constexpr ArgSpec for_realm{.name = "realm", .type = ArgType::integer, .help = "for this realm alone (otherwise for all of them)",
    .min = link::limits::min_realm_id, .max = link::limits::max_realm_id};
constexpr std::array rule_list_args{ArgSpec{.name = "begins", .type = ArgType::text, .help = "the beginning of the name", .positional = true, .max_length = 64}, for_realm};
constexpr std::array rule_args{rule_name, for_realm};
constexpr std::array rule_set_args{rule_name,
    ArgSpec{.name = "value", .type = ArgType::text, .help = "a number", .required = true, .positional = true, .max_length = 32}, for_realm};

constexpr std::array<CommandSpec, 25> own{{
    {"rule.list", "list the rules of the game that can be changed, with what they are worth", rule_list_args, false},
    {"rule.show", "show a rule, and who changed it", rule_args, false},
    {"rule.set", "change a rule; the original is kept", rule_set_args, true},
    {"rule.reset", "take back what was changed of a rule by hand", rule_args, true},
    {"char.list", "list the characters of a realm", list_args, false},
    {"char.count", "how many characters a realm has", realm_args, false},
    {"char.show", "show a character", who_args, false},
    {"char.rename", "give a character another name", rename_args, true},
    {"char.ask_name", "its player gives it another name before it enters the world again", who_args, true},
    {"char.delete", "delete a character (it can be given back for characters.trash_days, then it is erased)", who_args, true},
    {"char.restore", "give a deleted character back", restore_args, true},
    {"char.erase", "erase a deleted character for good, with all it had", erase_args, true},
    {"char.resume", "let a character that was set aside be played again", who_args, true},
    {"char.reserve", "keep a name from being taken", name_args, true},
    {"char.release", "let a reserved name be taken again", name_args, true},
    {"char.reserved", "list the reserved names", realm_args, false},
    {"guild.list", "list the guilds of a realm", guild_list_args, false},
    {"guild.show", "show a guild, its ranks and its members", guild_args, false},
    {"guild.create", "make a guild, without a charter", guild_create_args, true},
    {"guild.disband", "end a guild, for good", guild_args, true},
    {"ticket.list", "list what the players wrote to the game masters and nobody answered, the oldest first", ticket_list_args, false},
    {"ticket.show", "show a ticket", ticket_args, false},
    {"ticket.close", "answer a ticket and close it; without an answer, it is only closed", ticket_close_args, true},
    {"ticket.assign", "say who takes care of a ticket", ticket_assign_args, true},
    {"ticket.note", "write a note on a ticket, for the game masters", ticket_note_args, true},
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
    case Why::not_deleted: return fail(code::conflict, "this character is not deleted: cm char delete first");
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

json::object to_json(GuildLine const& one)
{
    return {{"id", one.guild}, {"name", one.name}, {"leader", one.leader}, {"members", one.members}, {"created_at", one.created_at}};
}

// By its name; otherwise by its number, when it is one (a name may be made of digits).
cm::expected<msg::GuildMirror, admin::ApiError> find_guild(store::Database& db, std::int64_t on, std::string const& text)
{
    auto const named = guild_list(db, on, 1, text);
    if (!named)
        return cm::unexpected(admin::from_store(named.error()));
    std::uint32_t number = 0;
    if (!named->empty())
        number = named->front().guild;
    else if (auto const [end, error] = std::from_chars(text.data(), text.data() + text.size(), number);
             error != std::errc{} || end != text.data() + text.size())
        return fail(code::not_found, "no such guild on this realm");
    auto found = guilds_of(db, on, std::array{number});
    if (!found)
        return cm::unexpected(admin::from_store(found.error()));
    if (found->empty())
        return fail(code::not_found, "no such guild on this realm");
    return std::move(found->begin()->second);
}

json::object to_json(msg::GuildMirror const& guild)
{
    json::array ranks;
    for (auto const& one : guild.ranks)
        ranks.push_back(json::object{{"rank", one.rank}, {"name", one.name}, {"rights", one.rights}});
    json::array members;
    std::string_view leader;
    for (auto const& one : guild.members)
    {
        if (one.character == guild.leader)
            leader = one.name;
        members.push_back(json::object{{"id", one.character}, {"name", one.name}, {"rank", one.rank}, {"level", one.level}});
    }
    return {{"id", guild.guild}, {"name", guild.name}, {"leader", leader}, {"created_at", guild.created_at}, {"motd", guild.motd}, {"info", guild.info},
        {"ranks", std::move(ranks)}, {"members", std::move(members)}};
}

Work guild_work(std::string_view verb, admin::Args const& args, std::int64_t on, std::int64_t now)
{
    auto const guild = std::string{args.text("guild").value_or("")};
    if (verb == "guild.list")
        return [on, limit = args.integer("limit").value_or(100)](store::Database& db, Echo&) -> Result {
            auto found = guild_list(db, on, limit + 1);
            if (!found)
                return cm::unexpected(admin::from_store(found.error()));
            bool const more = std::ssize(*found) > limit;
            if (more)
                found->pop_back();
            json::array rows;
            for (auto const& one : *found)
                rows.push_back(to_json(one));
            return json::object{{"guilds", std::move(rows)}, {"more", more}};
        };
    if (verb == "guild.show")
        return [on, guild](store::Database& db, Echo&) -> Result {
            return find_guild(db, on, guild).transform([](msg::GuildMirror const& found) { return json::value(to_json(found)); });
        };
    if (verb == "guild.disband")
        return [on, guild](store::Database& db, Echo& echo) -> Result {
            auto const found = find_guild(db, on, guild);
            if (!found)
                return cm::unexpected(found.error());
            if (auto const done = end_guild(db, echo.news, on, found->guild); !done)
                return cm::unexpected(admin::from_store(done.error()));
            return json::object{{"id", found->guild}, {"name", found->name}, {"members", found->members.size()}, {"disbanded", true}};
        };
    return [on, guild, leader = std::string{args.text("leader").value_or("")}, now](store::Database& db, Echo& echo) -> Result {
        auto const chosen = find(db, on, leader);
        if (!chosen)
            return fail(chosen.error());
        auto const made = create_guild(db, echo.news, on, guild, chosen->id, now);
        if (!made)
            return cm::unexpected(admin::from_store(made.error()));
        switch (made->result)
        {
        case GuildMade::made: return json::object{{"id", made->guild}, {"name", guild}, {"leader", chosen->name}};
        case GuildMade::name_taken: return fail(code::conflict, "this name is taken on this realm");
        case GuildMade::name_invalid: return fail(code::invalid_argument, "guild: 24 letters at most, and no space around it");
        case GuildMade::no_leader: return fail(code::not_found, "leader: no such character on this realm");
        case GuildMade::leader_has_one: return fail(code::conflict, "leader: this character is in a guild already");
        case GuildMade::no_number: break;
        }
        return fail(code::unavailable, "no number is left for a guild");
    };
}

std::string_view name_of(msg::TicketState state)
{
    switch (state)
    {
    case msg::TicketState::open: return "open";
    case msg::TicketState::closed: return "closed";
    case msg::TicketState::abandoned: return "abandoned";
    case msg::TicketState::answered: return "answered"; // not read yet
    }
    return "?";
}

json::object line_of(Ticket const& one)
{
    json::object out{{"id", one.id}, {"character", one.author}, {"state", name_of(one.state)}, {"created_at", one.created_at}, {"assignee", nullptr}, {"text", one.text}};
    if (one.assignee != 0)
        out["assignee"] = one.assignee;
    return out;
}

json::object to_json(Ticket const& one)
{
    auto out = line_of(one);
    out["character_id"] = one.character;
    out["account"] = one.account; // of its player
    out["category"] = one.category;
    out["updated_at"] = one.updated_at;
    if (one.seen_at)
        out["seen_at"] = *one.seen_at;
    if (one.closed_at)
        out["closed_at"] = *one.closed_at;
    out["map"] = one.map;
    out["position"] = std::format("{:.2f} {:.2f} {:.2f}", one.x, one.y, one.z);
    out["answer"] = one.answer;
    out["notes"] = one.notes;
    return out;
}

Work ticket_work(std::string_view verb, admin::Args const& args, std::int64_t on, std::int64_t now)
{
    if (verb == "ticket.list")
        return [on, all = args.boolean("all").value_or(false), limit = args.integer("limit").value_or(100)](store::Database& db, Echo&) -> Result {
            auto found = tickets_of(db, on, all, limit + 1);
            if (!found)
                return cm::unexpected(admin::from_store(found.error()));
            bool const more = std::ssize(*found) > limit;
            if (more)
                found->pop_back();
            json::array rows;
            for (auto const& one : *found)
                rows.push_back(line_of(one));
            return json::object{{"tickets", std::move(rows)}, {"more", more}};
        };
    auto const id = args.required_integer("number");
    auto const show = [on, id](store::Database& db) -> Result {
        auto const found = find_ticket(db, on, id);
        if (!found)
            return cm::unexpected(admin::from_store(found.error()));
        if (!*found)
            return fail(code::not_found, "no such ticket on this realm");
        return to_json(**found);
    };
    if (verb == "ticket.show")
        return [show](store::Database& db, Echo&) -> Result { return show(db); };
    using Change = std::function<cm::expected<Handled, store::Error>(store::Database&, News&)>;
    auto change = verb == "ticket.close" ? Change{[on, id, now, answer = std::string{args.text("answer").value_or("")}](
                                                      store::Database& db, News& news) { return close_ticket(db, news, on, id, answer, now); }}
        : verb == "ticket.assign"        ? Change{[on, id, now, to = args.required_integer("account")](
                                               store::Database& db, News& news) { return assign_ticket(db, news, on, id, to, now); }}
                                         : Change{[on, id, now, line = std::string{args.text("text").value_or("")}](
                                               store::Database& db, News& news) { return note_ticket(db, news, on, id, line, now); }};
    return [show, change = std::move(change)](store::Database& db, Echo& echo) -> Result {
        auto const done = change(db, echo.news);
        if (!done)
            return cm::unexpected(admin::from_store(done.error()));
        switch (*done)
        {
        case Handled::over: return fail(code::conflict, "this ticket is over");
        case Handled::too_long: return fail(code::conflict, "the notes of this ticket are full");
        case Handled::done:
        case Handled::not_found: break;
        }
        return show(db);
    };
}

} // namespace

std::span<const CommandSpec> store_commands() noexcept
{
    return table;
}

cm::expected<Work, admin::ApiError> prepare(
    CommandSpec const& command, admin::Args const& args, std::int64_t on, CreationRules const& rules, std::int64_t now, std::int64_t kept)
{
    auto const text = [&](std::string_view key) { return std::string{args.text(key).value_or("")}; };
    auto const verb = command.name;
    if (admin::domain_of(verb) == "guild")
        return guild_work(verb, args, on, now);
    if (admin::domain_of(verb) == "ticket")
        return ticket_work(verb, args, on, now);
    if (verb == "char.list")
        return Work{[on, begins = text("begins"), account = args.integer("account"), deleted = args.boolean("deleted").value_or(false),
                        limit = args.integer("limit").value_or(100), kept](store::Database& db, Echo&) -> Result {
            // One more than asked tells whether there are others.
            auto found = search_characters(db, on, begins, account, deleted, limit + 1);
            if (!found)
                return cm::unexpected(admin::from_store(found.error()));
            bool const more = std::ssize(*found) > limit;
            if (more)
                found->pop_back();
            json::array rows;
            for (auto const& one : *found)
            {
                rows.push_back(to_json(one));
                if (one.deleted_at)
                    rows.back().get_object()["erase_at"] = *one.deleted_at + kept;
            }
            return json::object{{"characters", std::move(rows)}, {"more", more}};
        }};
    if (verb == "char.count")
        return Work{[on](store::Database& db, Echo&) -> Result {
            auto const found = db.scalar_int64("SELECT count(*) FROM character_identity WHERE realm_id = ? AND deleted_at IS NULL", on);
            if (!found)
                return cm::unexpected(admin::from_store(found.error()));
            return json::object{{"characters", found->value_or(0)}};
        }};
    if (verb == "char.show")
        return Work{[on, wanted = text("character")](store::Database& db, Echo&) -> Result {
            auto const found = find(db, on, wanted);
            if (!found)
                return fail(found.error());
            return to_json(*found);
        }};
    if (verb == "char.rename")
        return Work{[on, wanted = text("character"), to = text("name"), naming = rules.naming](store::Database& db, Echo& echo) -> Result {
            auto const found = find(db, on, wanted);
            if (!found)
                return fail(found.error());
            auto const done = rename_character(db, echo.news, on, found->id, to, naming);
            if (!done)
                return fail(done.error());
            return json::object{{"id", found->id}, {"name", *done}, {"before", found->name}};
        }};
    if (verb == "char.ask_name")
        return Work{[on, wanted = text("character")](store::Database& db, Echo&) -> Result {
            auto const found = find(db, on, wanted);
            if (!found)
                return fail(found.error());
            auto const asked = ask_for_a_name(db, on, found->id);
            if (!asked)
                return fail(asked.error());
            return json::object{{"id", found->id}, {"name", found->name}, {"must_rename", true}, {"already", !*asked}, {"in_world", found->held_by != 0}};
        }};
    if (verb == "char.delete")
        return Work{[on, wanted = text("character"), now](store::Database& db, Echo& echo) -> Result {
            auto const found = find(db, on, wanted);
            if (!found)
                return fail(found.error());
            if (auto const done = delete_character(db, echo.news, on, found->id, now); !done)
                return fail(done.error());
            return json::object{{"id", found->id}, {"account", found->account}, {"name", found->name}, {"deleted_at", now},
                {"to_restore", std::format("cm char restore {} --realm {}", found->id, on)}};
        }};
    if (verb == "char.restore")
        return Work{[on, id = args.required_integer("number"), to = text("name"), rules](store::Database& db, Echo&) -> Result {
            auto const done = restore_character(db, on, id, rules, to.empty() ? std::nullopt : std::optional<std::string_view>{to});
            if (!done)
                return fail(done.error());
            return to_json(*done);
        }};
    if (verb == "char.erase")
    {
        if (!args.boolean("yes").value_or(false))
            return fail(code::invalid_argument, admin::not_confirmed);
        return Work{[on, id = args.required_integer("number"), now](store::Database& db, Echo& echo) -> Result {
            auto const done = erase_character(db, echo, on, id, now, true);
            if (!done)
                return fail(done.error());
            return json::object{{"id", done->id}, {"account", done->account}, {"name", done->name}, {"erased", true}};
        }};
    }
    if (verb == "char.resume")
        return Work{[on, wanted = text("character")](store::Database& db, Echo&) -> Result {
            auto const found = find(db, on, wanted);
            if (!found)
                return fail(found.error());
            auto const done = put_back(db, on, found->id);
            if (!done)
                return fail(done.error());
            return json::object{{"id", found->id}, {"name", found->name}, {"was_set_aside", done->set_aside.value_or("")}};
        }};
    if (verb == "char.reserve")
        return Work{[on, wanted = text("name"), now](store::Database& db, Echo&) -> Result {
            auto const done = reserve_name(db, on, wanted, now);
            if (!done)
                return fail(done.error());
            return json::object{{"name", wanted}, {"reserved", true}, {"already", !*done}};
        }};
    if (verb == "char.release")
        return Work{[on, wanted = text("name")](store::Database& db, Echo&) -> Result {
            auto const done = release_name(db, on, wanted);
            if (!done)
                return cm::unexpected(admin::from_store(done.error()));
            if (!*done)
                return fail(code::not_found, "this name is not reserved on this realm");
            return json::object{{"name", wanted}, {"reserved", false}};
        }};
    if (verb == "char.reserved")
        return Work{[on](store::Database& db, Echo&) -> Result {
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
