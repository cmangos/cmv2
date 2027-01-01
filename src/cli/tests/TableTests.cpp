// SPDX-License-Identifier: MIT
// A service's table read back from api.commands, the command found in it, its words turned into arguments.
#define BOOST_TEST_MODULE cm_cli_table
#include <boost/test/included/unit_test.hpp>

#include "Commands.h"
#include "cli/Table.h"

#include <boost/json/parse.hpp>
#include <boost/json/serialize.hpp>

#include <string>
#include <string_view>
#include <utility>

namespace cli = cm::cli;
namespace json = boost::json;
using namespace cm::cli::test;

namespace
{

// The same table as the command line sees it: described by the service (api.commands), read back.
cli::CommandTable const& read_back()
{
    static auto const described = cm::admin::describe_commands(table);
    static auto read = cli::CommandTable::from_json(described);
    if (!read)
        BOOST_FAIL(read.error());
    return *read;
}

// Both tables give the same arguments.
json::object args_of(std::initializer_list<char const*> list)
{
    auto const all = words(list);
    auto const parsed = cli::parse_invocation(table, all);
    if (!parsed)
        BOOST_FAIL(parsed.error());
    auto const again = cli::parse_invocation(read_back().commands(), all);
    BOOST_REQUIRE(again.has_value());
    BOOST_TEST(json::serialize(again->args) == json::serialize(parsed->args));
    return parsed->args;
}

std::string refusal(std::initializer_list<char const*> list)
{
    auto const all = words(list);
    auto const parsed = cli::parse_invocation(table, all);
    if (parsed)
        BOOST_FAIL("should have been refused: " + json::serialize(parsed->args));
    auto const again = cli::parse_invocation(read_back().commands(), all);
    BOOST_TEST(!again.has_value());
    return parsed.error();
}

} // namespace

BOOST_AUTO_TEST_SUITE(tables)

BOOST_AUTO_TEST_CASE(a_described_table_reads_back_the_same)
{
    auto const& read = read_back();
    BOOST_REQUIRE(read.commands().size() == table.size());
    BOOST_TEST(json::serialize(cm::admin::describe_commands(read.commands())) ==
               json::serialize(cm::admin::describe_commands(table)));
    auto const* lift = cm::admin::find_command(read.commands(), "ban.lift");
    BOOST_REQUIRE(lift != nullptr);
    BOOST_TEST(lift->writes);
    BOOST_REQUIRE(lift->args.size() == 2u);
    BOOST_TEST((lift->args[0].type == ArgType::choice));
    BOOST_TEST(lift->args[0].choices.size() == 2u);
    BOOST_TEST(lift->args[0].choices[1].name == "ip");
    BOOST_TEST(lift->args[0].choices[1].value == 2);
    auto const* ban = cm::admin::find_command(read.commands(), "ban.account");
    BOOST_REQUIRE(ban != nullptr);
    BOOST_TEST(ban->args[2].rest); // api.commands says which positional takes the remaining words

    // Moved, it still points to its own texts.
    auto moved = cli::CommandTable::from_json(cm::admin::describe_commands(table));
    BOOST_REQUIRE(moved.has_value());
    auto const kept = std::move(*moved);
    BOOST_TEST(cm::admin::find_command(kept.commands(), "realm.setting.set") != nullptr);
}

BOOST_AUTO_TEST_CASE(what_is_not_a_table_is_refused)
{
    auto const refused = [](std::string_view text) {
        auto const result = cli::CommandTable::from_json(json::parse(text));
        return result ? std::string{} : result.error();
    };
    BOOST_TEST(refused(R"({"commands":[]})").empty());
    BOOST_TEST(!refused(R"({"pong":true})").empty());
    BOOST_TEST(!refused(R"({"commands":[1]})").empty());
    BOOST_TEST(!refused(R"({"commands":[{"name":"a.b","writes":false}]})").empty()); // no summary
    BOOST_TEST(!refused(R"({"commands":[{"name":"a.b","summary":"s","writes":false,"args":[{"name":"x",
        "type":"colour","help":"h"}]}]})")
                    .empty());
    BOOST_TEST(!refused(R"({"commands":[{"name":"a.b","summary":"s","writes":false,"args":[{"name":"x",
        "type":"choice","help":"h","choices":{"a":"b"}}]}]})")
                    .empty());
    BOOST_TEST(!refused(R"({"commands":[{"name":"a.b","summary":"s","writes":"yes"}]})").empty());
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(arguments)

BOOST_AUTO_TEST_CASE(commands_are_found_by_their_words)
{
    auto const found = [](std::initializer_list<char const*> list) {
        auto const all = words(list);
        auto const result = cli::find_command(table, all);
        return result.command == nullptr ? std::string{"-"}
                                         : std::string{result.command->name} + "/" + std::to_string(result.words);
    };
    BOOST_TEST(found({"status"}) == "status/1");
    BOOST_TEST(found({"account", "create", "bob"}) == "account.create/2");
    BOOST_TEST(found({"realm", "set", "x"}) == "realm.set/2");
    BOOST_TEST(found({"realm", "setting", "set", "x", "k", "v"}) == "realm.setting.set/3");
    BOOST_TEST(found({"realm", "setting"}) == "-");
    BOOST_TEST(found({"account"}) == "-");
    BOOST_TEST(found({"nothing", "here"}) == "-");
}

// Not given, it is not an error: it is asked for.
BOOST_AUTO_TEST_CASE(what_cannot_be_undone_is_confirmed)
{
    auto const parsed = [](std::initializer_list<char const*> list) {
        auto const all = words(list);
        auto out = cli::parse_invocation(read_back().commands(), all);
        BOOST_REQUIRE(out.has_value());
        return std::pair{json::serialize(out->args), out->confirmation != nullptr};
    };
    BOOST_TEST((parsed({"account", "erase", "Bob"}) == std::pair{std::string{R"({"name":"Bob"})"}, true}));
    BOOST_TEST((parsed({"account", "erase", "Bob", "--yes"}) == std::pair{std::string{R"({"name":"Bob","yes":true})"}, false}));
    BOOST_TEST((parsed({"account", "erase", "--yes", "Bob"}) == std::pair{std::string{R"({"yes":true,"name":"Bob"})"}, false}));
    BOOST_TEST((parsed({"account", "erase", "Bob", "--yes=no"}) == std::pair{std::string{R"({"name":"Bob","yes":false})"}, false}));
    BOOST_TEST(!parsed({"account", "show", "Bob"}).second);
}

BOOST_AUTO_TEST_CASE(positional_and_named_arguments)
{
    auto const all = words({"account", "create", "Bob", "--gm", "3", "--expansion=tbc", "--email", "b@x.org"});
    auto const created = cli::parse_invocation(read_back().commands(), all);
    BOOST_REQUIRE(created.has_value());
    BOOST_TEST(created->command->name == "account.create");
    BOOST_TEST(json::serialize(created->args) == R"({"name":"Bob","gm":3,"expansion":"tbc","email":"b@x.org"})");
    BOOST_REQUIRE(created->passwords.size() == 1u);
    BOOST_TEST(created->passwords[0]->name == "password");

    // '-' and '_' alike; a boolean alone means true; numbers in hexadecimal.
    BOOST_TEST(json::serialize(args_of({"account", "set", "bob", "--locked", "--locked-ip", "1.2.3.4", "--flags",
                   "0x10"})) == R"({"name":"bob","locked":true,"locked_ip":"1.2.3.4","flags":16})");
    BOOST_TEST(json::serialize(args_of({"realm", "set", "1", "--online", "off", "--allowed_security", "2"})) ==
               R"({"realm":"1","online":false,"allowed_security":2})");
    BOOST_TEST((args_of({"realm", "set", "1", "--motd", "Hi\\nBob"}).at("motd") == "Hi\nBob"));
    BOOST_TEST((args_of({"realm", "set", "1", "--motd", ""}).at("motd") == ""));
    BOOST_TEST(json::serialize(args_of({"account", "totp", "bob", "on"})) == R"({"name":"bob","enable":true})");
    // A positional given by name is skipped in the order.
    BOOST_TEST(json::serialize(args_of({"ban", "account", "--name", "bob", "7d"})) == R"({"name":"bob","duration":"7d"})");
}

BOOST_AUTO_TEST_CASE(rest_durations_and_the_end_of_options)
{
    BOOST_TEST(json::serialize(args_of({"ban", "account", "bob", "7d", "spamming", "the", "trade", "chat"})) ==
               R"({"name":"bob","duration":"7d","reason":"spamming the trade chat"})");
    BOOST_TEST(json::serialize(args_of({"ban", "ip", "10.0.0.1", "3600"})) == R"({"ip":"10.0.0.1","duration":3600})");
    BOOST_TEST(json::serialize(args_of({"ban", "account", "bob", "permanent", "--", "--odd", "reason"})) ==
               R"({"name":"bob","duration":"permanent","reason":"--odd reason"})");
    BOOST_TEST(json::serialize(args_of({"setting", "set", "log.file", ""})) == R"({"key":"log.file","value":""})");
    BOOST_TEST(json::serialize(args_of({"realm", "setting", "set", "Orchard", "Motd", "Welcome", "home"})) ==
               R"({"realm":"Orchard","key":"Motd","value":"Welcome home"})");
    BOOST_TEST(json::serialize(args_of({"ban", "lift", "ip", "10.0.0.1"})) == R"({"kind":"ip","target":"10.0.0.1"})");
}

BOOST_AUTO_TEST_CASE(mistakes_are_refused_before_anything_is_sent)
{
    BOOST_TEST(refusal({"account", "frob"}).find("unknown command") != std::string::npos);
    BOOST_TEST(refusal({"account", "create"}).find("<name> is missing") != std::string::npos);
    BOOST_TEST(refusal({"account", "create", "bob", "--gm"}).find("value is missing") != std::string::npos);
    BOOST_TEST(refusal({"account", "create", "bob", "--colour", "red"}).find("unknown option --colour") !=
               std::string::npos);
    BOOST_TEST(refusal({"account", "show", "bob", "extra"}).find("unexpected argument 'extra'") != std::string::npos);
    BOOST_TEST(refusal({"account", "set", "bob", "--gm", "three"}).find("an integer") != std::string::npos);
    BOOST_TEST(refusal({"account", "set", "bob", "--gm=--5"}).contains("an integer"));
    BOOST_TEST(refusal({"account", "set", "bob", "--gm", "1", "--gm", "2"}).find("twice") != std::string::npos);
    BOOST_TEST(refusal({"account", "totp", "bob", "maybe"}).find("on or off") != std::string::npos);
    BOOST_TEST(refusal({"account", "create", "bob", "--password", "x", "--password", "y"}).contains("twice"));
}

BOOST_AUTO_TEST_CASE(a_password_that_may_be_left_out_is_asked_only_when_wanted)
{
    auto const asked = [](std::initializer_list<char const*> list) {
        auto const all = words(list);
        auto const parsed = cli::parse_invocation(read_back().commands(), all);
        BOOST_REQUIRE(parsed.has_value());
        return parsed->passwords.size();
    };
    BOOST_TEST(asked({"service", "database", "store", "a.db"}) == 0U);
    BOOST_TEST(asked({"service", "database", "store", "mysql://u@h/d", "--secret"}) == 1U);
    BOOST_TEST(asked({"service", "database", "--secret", "--secret", "--name", "store"}) == 1U);
    BOOST_TEST(asked({"account", "create", "bob"}) == 1U); // this one is needed
    BOOST_TEST(asked({"account", "create", "bob", "--password"}) == 1U);
    BOOST_TEST(asked({"account", "create", "--password", "--gm", "1", "bob"}) == 1U);
}

BOOST_AUTO_TEST_CASE(a_password_given_is_not_asked)
{
    auto const given = [](std::initializer_list<char const*> list, char const* argument) {
        auto const all = words(list);
        auto const parsed = cli::parse_invocation(read_back().commands(), all);
        BOOST_REQUIRE_MESSAGE(parsed, (parsed ? std::string{} : parsed.error()));
        BOOST_TEST(parsed->passwords.empty());
        return std::string{parsed->args.at(argument).as_string()};
    };
    BOOST_TEST(given({"account", "create", "bob", "--password", "hush"}, "password") == "hush");
    BOOST_TEST(given({"account", "create", "--password=--hush", "bob"}, "password") == "--hush");
    BOOST_TEST(given({"service", "database", "store", "mysql://u@h/d", "--secret", "hush"}, "secret") == "hush");
    BOOST_TEST(given({"service", "database", "store", "mysql://u@h/d", "--secret", "hush"}, "location") == "mysql://u@h/d");
}

BOOST_AUTO_TEST_SUITE_END()
