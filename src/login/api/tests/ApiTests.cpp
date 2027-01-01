// SPDX-License-Identifier: MIT
// The commands without their socket: the messages, the argument checks, and every command against a test database (effects checked
// in the tables, and through the login's own reading of them). On SQLite, or on the server of CM_TEST_ENGINE (TestData.h).
#define BOOST_TEST_MODULE cm_login_api
#include <boost/test/included/unit_test.hpp>

#include <cm/test/Parts.h>

#include "login/api/Admin.h"
#include "login/api/Commands.h"
#include "rules/Database.h"
#include "rules/Game.h"
#include "rules/Rules.h"
#include "login/db/Accounts.h"
#include "login/db/Database.h"
#include "login/db/Image.h"
#include "login/db/Settings.h"
#include "login/db/tests/TestData.h"
#include "login/protocol/MemorySources.h"

#include <cm/admin/Dispatcher.h>
#include <cm/admin/Envelope.h>
#include <cm/crypto/Srp6.h>
#include <cm/crypto/Totp.h>
#include <cm/link/Limits.h>

#include <boost/json/parse.hpp>
#include <boost/json/serialize.hpp>

#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <iterator>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace cm;
using namespace cm::login;
using namespace cm::login::test;
namespace json = boost::json;

namespace
{

store::Settings load_settings(store::Database& db)
{
    auto settings = db::load_settings(db);
    BOOST_REQUIRE(settings.has_value());
    return std::move(*settings);
}

constexpr std::int64_t start_time = data_epoch + 1000;

struct Events final : api::AdminEvents
{
    void account_changed(std::int64_t id, bool deleted) override { told.push_back(std::format("{} {}", deleted ? "deleted" : "changed", id)); }
    void account_banned(std::int64_t id) override { told.push_back(std::format("banned {}", id)); }
    void address_banned(std::string const& ip) override { told.push_back("banned " + ip); }
    std::vector<std::string> told;
};

struct Api
{
    TestDatabase place;
    store::Database& db = *place;
    store::Settings settings = load_settings(db);
    ManualClock clock{start_time};
    crypto::SeededRandom random{7};
    MemorySessionKeys keys;
    Events events;
    std::vector<std::string> changed;
    std::vector<std::string> observed;
    std::vector<std::function<void()>> later; // the answers, when they are held
    bool hold = false;
    admin::Dispatcher dispatcher{"login", api::login_commands()};
    api::AdminContext context{.db = db,
        .settings = settings,
        .clock = clock,
        .random = random,
        .forget_session_key = [this](std::string_view account) { keys.erase(account); },
        .on_setting_changed =
            [this](std::string_view key) {
                changed.emplace_back(key);
                return std::vector<std::string>{};
            },
        .live_status = [](std::function<void(json::object)> const& done) { done({{"pid", 42}, {"database", json::object{{"path", "here"}}}}); },
        .events = &events,
        .run =
            [this](admin::CommandSpec const& command, std::function<api::Result(store::Database&)> const& handler,
                std::function<void(api::Result)> done) {
                auto result = as_the_writer(command, handler);
                if (!hold)
                    return done(std::move(result));
                later.emplace_back([done = std::move(done), result = std::move(result)] { done(result); });
            }};
    admin::Caller caller{"tester"};

    // `filled`: with the accounts and realms of TestData.h.
    explicit Api(bool filled = true)
    {
        if (auto const done = filled ? fill_accounts_and_realms(db) : cm::expected<void, store::Error>{}; !done)
            BOOST_FAIL(store::describe(done.error()));
        api::add_admin_commands(dispatcher, context);
        dispatcher.set_observer([this](admin::CommandSpec const& command, admin::Args const& args, admin::Caller const&,
                                    api::Result const&) {
            observed.push_back(std::string{command.name} + " " + json::serialize(args.values()));
        });
    }

    // The handler runs as in a writer whose first batch failed: once for nothing, then for good, each time in a savepoint of a
    // transaction. Reads run on a connection that is inside no write.
    api::Result as_the_writer(admin::CommandSpec const& command, std::function<api::Result(store::Database&)> const& handler)
    {
        if (!command.writes)
            return handler(db);
        std::optional<api::Result> result;
        for (bool const good : {false, true})
        {
            events.told.clear();
            auto tx = db.begin();
            BOOST_REQUIRE(tx.has_value());
            BOOST_REQUIRE(db.savepoint().has_value());
            result = handler(db);
            BOOST_REQUIRE(db.release_savepoint().has_value());
            if (good)
                BOOST_REQUIRE(tx->commit().has_value());
        }
        return std::move(*result);
    }

    void settings_set(std::string_view key, std::string_view value) { BOOST_REQUIRE(settings.set(db, key, value, start_time).has_value()); }

    api::Result run(std::string_view name, json::object args = {})
    {
        std::optional<api::Result> result;
        dispatcher.dispatch_async(admin::Request{.id = 1, .name = std::string{name}, .args = std::move(args)}, caller,
            [&](api::Result answer) { result = std::move(answer); });
        BOOST_REQUIRE(result.has_value());
        return std::move(*result);
    }

    json::value line(std::string_view request)
    {
        std::string reply;
        dispatcher.handle_line_async(request, caller, [&](std::string answer) { reply = std::move(answer); });
        return json::parse(reply);
    }

    json::object ok(std::string_view name, json::object args = {})
    {
        auto const result = run(name, std::move(args));
        if (!result)
            BOOST_FAIL(std::string{name} + ": " + result.error().code + ": " + result.error().message);
        BOOST_REQUIRE(result->is_object());
        return result->as_object();
    }

    std::string error(std::string_view name, json::object args = {})
    {
        auto const result = run(name, std::move(args));
        if (result)
            BOOST_FAIL(std::string{name} + " should have failed: " + json::serialize(*result));
        return result.error().code;
    }

    std::int64_t value(std::string_view sql)
    {
        auto const read = db.scalar_int64(sql);
        BOOST_REQUIRE(read.has_value());
        return read->value_or(-1);
    }

    std::string text(std::string_view sql)
    {
        auto row = db.query(sql);
        BOOST_REQUIRE(row.has_value());
        BOOST_REQUIRE(row->next().value_or(false));
        return row->text(0);
    }

    std::optional<AccountRecord> account(std::string_view name)
    {
        StoredAccounts accounts{db};
        auto found = accounts.find_account(name, clock.unix_now());
        BOOST_REQUIRE(found.has_value());
        return std::move(*found);
    }
};

std::string field(json::object const& object, std::string_view key)
{
    auto const* value = object.if_contains(key);
    if (value == nullptr)
        return "<none>";
    if (value->is_string())
        return std::string{std::string_view{value->get_string()}};
    return json::serialize(*value);
}

// The verifier of `password` for this salt, as the login checks it.
bool password_matches(std::optional<AccountRecord> const& account, std::string_view password)
{
    BOOST_REQUIRE(account.has_value());
    auto const identity = crypto::srp6::identity_hash(account->name, password);
    BOOST_REQUIRE(identity.has_value());
    auto const verifier = crypto::srp6::make_verifier(account->salt, *identity);
    BOOST_REQUIRE(verifier.has_value());
    return *verifier == account->verifier;
}

SessionKeyEntry key_of(std::string_view account)
{
    return SessionKeyEntry{1, std::string{account}, {}, "127.0.0.1", 8606, start_time + 3600};
}

} // namespace

BOOST_AUTO_TEST_SUITE(api_messages)

BOOST_AUTO_TEST_CASE(lines_in_lines_out)
{
    Api api;
    auto const reply = api.line(R"({"op":"cmd","id":"a","name":"api.ping"})");
    BOOST_TEST(reply.at("op").as_string() == "reply");
    BOOST_TEST(reply.at("id").as_string() == "a");
    BOOST_TEST(reply.at("ok").as_bool());
    BOOST_TEST(reply.at("data").at("pong").as_bool());

    auto const bad = api.line("{nope");
    BOOST_TEST(bad.at("id").is_null());
    BOOST_TEST(bad.at("error").at("code").as_string() == "bad_request");

    auto const unknown = api.line(R"({"op":"cmd","id":2,"name":"no.such"})");
    BOOST_TEST(unknown.at("id").as_int64() == 2);
    BOOST_TEST(unknown.at("error").at("code").as_string() == "unknown_command");
}

// The fuzzer's starting corpus (src/login/api/fuzz/seeds: one request per file) stays valid: each, on the fuzzer's start (the
// account bob and the realm Fuzz), is a known command with valid arguments, answered `ok` or `not_found`.
BOOST_AUTO_TEST_CASE(the_fuzzers_seeds_are_valid_requests)
{
    std::size_t count = 0;
    for (auto const& entry : std::filesystem::directory_iterator{std::filesystem::path{CM_LOGIN_FUZZ_SEEDS}})
    {
        BOOST_TEST_CONTEXT(entry.path().filename().string())
        {
            std::ifstream in{entry.path(), std::ios::binary};
            std::string const line{std::istreambuf_iterator<char>{in}, {}};
            BOOST_TEST(line.find('\n') == std::string::npos); // one line, as the fuzzer takes it
            Api api{false};
            api.ok("account.create", {{"name", "bob"}, {"password", "pw"}});
            api.ok("realm.create", {{"name", "Fuzz"}});
            auto const reply = api.line(line).as_object();
            if (!reply.at("ok").as_bool())
                BOOST_TEST(reply.at("error").at("code").as_string() == "not_found", json::serialize(reply));
            ++count;
        }
    }
    BOOST_TEST(count >= 30U);
}

// A command that is under way keeps nothing waiting: another one is answered meanwhile. What must follow a durable change waits
// for it.
BOOST_AUTO_TEST_CASE(commands_are_answered_later)
{
    Api api;
    api.keys.put(SessionKeyEntry{player_id, "PLAYER", {}, "127.0.0.1", 12340, start_time + 3600});
    api.hold = true;
    std::vector<std::string> answers;
    auto const ask = [&](std::string name, json::object args) {
        api.dispatcher.dispatch_async(admin::Request{.id = 1, .name = name, .args = std::move(args)}, api.caller,
            [&answers, name](api::Result const& result) { answers.push_back(name + (result ? " ok" : " " + result.error().code)); });
    };
    ask("account.password", {{"name", "player"}, {"password", "fresh"}});
    ask("account.list", {});
    ask("status", {});
    ask("account.show", {{"name", 3}}); // refused before anything runs
    ask("api.ping", {});
    BOOST_TEST(answers == (std::vector<std::string>{"account.show invalid_argument", "api.ping ok"}), boost::test_tools::per_element());
    BOOST_TEST(api.keys.find("PLAYER", start_time).has_value());
    answers.clear();
    for (auto const& answer : api.later)
        answer();
    BOOST_TEST(answers == (std::vector<std::string>{"account.password ok", "account.list ok", "status ok"}),
        boost::test_tools::per_element());
    BOOST_TEST(!api.keys.find("PLAYER", start_time).has_value());
    BOOST_TEST(api::is_long_read("account.list"));
    BOOST_TEST(api::is_long_read("ban.list"));
    BOOST_TEST(api::is_long_read("rule.rows"));
    BOOST_TEST(!api::is_long_read("account.create"));
}

// Without a runner, at once on the database given.
BOOST_AUTO_TEST_CASE(commands_run_without_a_runner)
{
    Api api;
    api.context.run = nullptr;
    BOOST_TEST(api.ok("account.create", {{"name", "bob"}, {"password", "pw"}}).at("id").as_int64() >= 10);
    BOOST_TEST(api.error("account.create", {{"name", "bob"}, {"password", "pw"}}) == "conflict");
}

BOOST_AUTO_TEST_CASE(the_server_is_told_who_is_concerned)
{
    Api api;
    auto const told = [&](std::string_view name, json::object args) {
        api.ok(name, std::move(args));
        return api.events.told.size() == 1 ? api.events.told.front() : std::to_string(api.events.told.size()) + " events";
    };
    BOOST_TEST(told("account.set", {{"name", "player"}, {"gm", 1}}) == "changed 1");
    BOOST_TEST(told("ban.account", {{"name", "gm"}, {"duration", "1h"}}) == "banned 2");
    BOOST_TEST(told("ban.ip", {{"ip", "10.0.0.1"}, {"duration", "1h"}}) == "banned 10.0.0.1");
    BOOST_TEST(told("account.delete", {{"name", "gm"}}) == "deleted 2");
    api.error("account.set", {{"name", "player"}, {"locked", true}}); // refused at its end: undone
    BOOST_TEST(api.events.told.empty());
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(api_arguments)

BOOST_AUTO_TEST_CASE(every_command_has_a_handler_and_a_description)
{
    Api api;
    auto const described = api.ok("api.commands");
    BOOST_TEST(described.at("commands").as_array().size() == api::login_commands().size());
    for (auto const& command : api::login_commands())
    {
        BOOST_TEST_CONTEXT(command.name)
        {
            auto const result = api.run(command.name, json::object{{"no_such_argument", 1}});
            BOOST_REQUIRE(!result.has_value());
            BOOST_TEST(result.error().code == "invalid_argument"); // checked before running, never unknown_command
            BOOST_TEST(!command.summary.empty());
            for (auto const& arg : command.args)
                BOOST_TEST(!arg.help.empty(), arg.name);
        }
    }
}

BOOST_AUTO_TEST_CASE(arguments_are_checked_and_normalised)
{
    Api api;
    struct Case
    {
        char const* command;
        json::object args;
    };
    std::vector<Case> const refused{
        {"account.show", {}},                                                         // missing
        {"account.show", {{"name", 3}}},                                              // not a text
        {"account.show", {{"name", "ABCDEFGHIJKLMNOPQ"}}},                            // 17 bytes
        {"account.show", {{"name", "a\tb"}}},                                         // control character
        {"account.set", {{"name", "player"}, {"gm", 4}}},                             // out of range
        {"account.set", {{"name", "player"}, {"gm", "3"}}},                           // a text, not an integer
        {"account.set", {{"name", "player"}, {"gm", 1.0}}},                           // a real, not an integer
        {"account.set", {{"name", "player"}, {"locked", 1}}},                         // not a boolean
        {"account.set", {{"name", "player"}, {"clients", "tbc,cata"}}},               // not a client
        {"account.set", {{"name", "player"}, {"clients", ""}}},                       // none at all
        {"account.set", {{"name", "player"}, {"clients", "any,tbc"}}},                // which one?
        {"realm.set", {{"realm", "Orchard"}, {"expansion", "cata"}}},                 // not a choice
        {"realm.set", {{"realm", "Orchard"}, {"expansion", 3}}},                      // number out of range
        {"account.set", {{"name", "player"}, {"flags", 4294967296}}},                 // over 32 bits
        {"ban.account", {{"name", "player"}, {"duration", "soon"}}},                  // not a duration
        {"ban.account", {{"name", "player"}, {"duration", 0}}},                       // zero
        {"ban.account", {{"name", "player"}, {"duration", -60}}},                     // negative
        {"ban.lift", {{"kind", "all"}, {"target", "x"}}},                             // not a lift kind
        {"realm.create", {{"name", "X"}, {"port", 0}}},                               // port 0
        {"setting.set", {{"key", "log.level"}}},                                      // value missing
        {"account.create", {{"name", "x"}, {"password", std::string(17, 'p')}}},      // password too long
    };
    for (auto const& c : refused)
    {
        BOOST_TEST_CONTEXT(c.command << " " << json::serialize(c.args))
        {
            BOOST_TEST(api.error(c.command, c.args) == "invalid_argument");
        }
    }
    // Choices by name (any case) or number, durations as text or seconds: all accepted.
    BOOST_TEST(api.ok("realm.set", {{"realm", "Orchard"}, {"expansion", "TBC"}}).at("expansion").as_int64() == 1);
    BOOST_TEST(api.ok("realm.set", {{"realm", "Orchard"}, {"expansion", 0}}).at("expansion").as_int64() == 0);
    auto const checked = admin::check_args(*admin::find_command(api::login_commands(), "ban.account"),
        json::object{{"name", "x"}, {"duration", "1h"}, {"reason", "r"}});
    BOOST_REQUIRE(checked.has_value());
    BOOST_TEST(checked->integer("duration").value() == 3600);
    auto const permanent =
        admin::check_args(*admin::find_command(api::login_commands(), "ban.account"), json::object{{"name", "x"}, {"duration", "permanent"}});
    BOOST_REQUIRE(permanent.has_value());
    BOOST_TEST(permanent->has("duration"));
    BOOST_TEST(!permanent->duration("duration").seconds.has_value());
    auto const seconds = admin::check_args(*admin::find_command(api::login_commands(), "ban.account"), json::object{{"name", "x"}, {"duration", 90}});
    BOOST_REQUIRE(seconds.has_value());
    BOOST_TEST(seconds->duration("duration").seconds.value() == 90);
}

BOOST_AUTO_TEST_CASE(passwords_never_reach_the_observer)
{
    Api api;
    api.ok("account.create", {{"name", "carol"}, {"password", "hunter2"}});
    api.ok("account.password", {{"name", "carol"}, {"password", "hunter3"}});
    BOOST_REQUIRE(api.observed.size() == 2u);
    for (auto const& line : api.observed)
    {
        BOOST_TEST(line.find("hunter") == std::string::npos, line);
        BOOST_TEST(line.find("carol") != std::string::npos, line);
    }
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(api_accounts)

BOOST_AUTO_TEST_CASE(create)
{
    Api api;
    auto const created =
        api.ok("account.create", {{"name", "NewGuy"}, {"password", "Secret1"}, {"gm", 2}, {"clients", "TBC, vanilla"},
                                     {"email", "new@example.org"}});
    BOOST_TEST(field(created, "name") == "NEWGUY");
    BOOST_TEST(created.at("id").as_int64() >= 10); // after the 9 test accounts
    BOOST_TEST(created.at("gm").as_int64() == 2);
    BOOST_TEST(json::serialize(created.at("clients")) == R"(["classic","tbc"])");
    BOOST_TEST(field(created, "email") == "new@example.org");
    BOOST_TEST(created.at("created_at").as_int64() == start_time);
    BOOST_TEST(created.at("banned").as_bool() == false);

    // The login finds it, with a verifier of that password (case-insensitive, as the clients send it).
    auto const account = api.account("NEWGUY");
    BOOST_TEST(account->credentials_valid);
    BOOST_TEST(password_matches(account, "SECRET1"));
    BOOST_TEST(!password_matches(account, "secret2"));

    // Defaults: player, any client.
    auto const plain = api.ok("account.create", {{"name", "plain"}, {"password", "p"}});
    BOOST_TEST(plain.at("gm").as_int64() == 0);
    BOOST_TEST(json::serialize(plain.at("clients")) == R"(["any"])");
    BOOST_TEST(api.account("PLAIN")->clients.any());

    BOOST_TEST(api.error("account.create", {{"name", "newguy"}, {"password", "x"}}) == "conflict");
    for (char const* name : {"", "a b", "a:b", "me@home", "a#b", "caf\xc3\xa9"})
        BOOST_TEST(api.error("account.create", {{"name", name}, {"password", "x"}}) == "invalid_argument", name);
    for (char const* password : {"", "pass\xc3\xa9"})
        BOOST_TEST(api.error("account.create", {{"name", "other"}, {"password", password}}) == "invalid_argument");
    BOOST_TEST(api.value("SELECT count(*) FROM account") == 11);
}

BOOST_AUTO_TEST_CASE(password_changes_and_forgets_the_session_key)
{
    Api api;
    api.keys.put(key_of("RESET"));
    auto const changed = api.ok("account.password", {{"name", "reset"}, {"password", "fresh"}});
    BOOST_TEST(field(changed, "name") == "RESET");
    auto const account = api.account("RESET");
    BOOST_TEST(account->credentials_valid);
    BOOST_TEST(password_matches(account, "fresh"));
    BOOST_TEST(!api.keys.find("RESET", start_time).has_value()); // no reconnect with the old session
    BOOST_TEST(api.error("account.password", {{"name", "nobody"}, {"password", "x"}}) == "not_found");
}

BOOST_AUTO_TEST_CASE(a_deleted_account_is_in_the_trash_and_can_be_given_back)
{
    Api api;
    api.keys.put(key_of("PLAYER"));
    auto const everybody = api.ok("account.list").at("total").as_int64();
    auto const deleted = api.ok("account.delete", {{"name", "player"}});
    BOOST_TEST(deleted.at("id").as_int64() == player_id);
    BOOST_TEST(deleted.at("deleted_at").as_int64() == start_time);
    BOOST_TEST(deleted.at("erase_at").as_int64() == start_time + 30 * 86'400);
    BOOST_TEST(field(deleted, "to_restore") == "cm account restore PLAYER");
    BOOST_TEST(api.account("PLAYER")->deleted);
    BOOST_TEST(!api.keys.find("PLAYER", start_time).has_value());

    // In its own list only; and nothing else of it changes.
    BOOST_TEST(api.ok("account.list").at("total").as_int64() == everybody - 1);
    BOOST_TEST(api.ok("account.list", {{"pattern", "PLAYER"}}).at("total").as_int64() == 0);
    api.settings_set("account.trash_days", "7");
    auto const trash = api.ok("account.list", {{"only", "trash"}});
    BOOST_TEST(trash.at("total").as_int64() == 1);
    BOOST_TEST(trash.at("counts").at("trash").as_int64() == 1);
    BOOST_TEST(trash.at("counts").at("all").as_int64() == everybody - 1);
    auto const& one = trash.at("accounts").at(0).as_object();
    BOOST_TEST(field(one, "name") == "PLAYER");
    BOOST_TEST(one.at("erase_at").as_int64() == start_time + 7 * 86'400);
    BOOST_TEST(!one.at("erasing").as_bool());
    BOOST_TEST(one.at("characters").is_null()); // nobody knows
    auto const shown = api.ok("account.show", {{"name", "player"}});
    BOOST_TEST(shown.at("deleted_at").as_int64() == start_time);
    BOOST_TEST(!api.ok("account.show", {{"name", "gm"}}).contains("deleted_at"));
    for (auto const& [name, args] : std::vector<std::pair<std::string, json::object>>{{"account.delete", {}}, {"account.create", {{"password", "p"}}},
             {"account.password", {{"password", "p"}}}, {"account.set", {{"gm", 1}}}, {"account.totp", {{"enable", true}}}, {"ban.account", {{"duration", "1h"}}}})
    {
        auto all = args;
        all["name"] = "player";
        BOOST_TEST(api.error(name, all) == "conflict", name);
    }
    BOOST_TEST(api.ok("status").at("totals").at("accounts_in_trash").as_int64() == 1);

    BOOST_TEST(field(api.ok("account.restore", {{"name", "player"}}), "name") == "PLAYER");
    BOOST_TEST(!api.account("PLAYER")->deleted);
    BOOST_TEST(api.error("account.restore", {{"name", "player"}}) == "conflict");
    BOOST_TEST(api.error("account.restore", {{"name", "nobody"}}) == "not_found");
    BOOST_TEST(api.ok("account.list").at("total").as_int64() == everybody);
}

BOOST_AUTO_TEST_CASE(erasing_is_confirmed_marks_and_cannot_be_undone)
{
    Api api;
    int begun = 0;
    api.context.on_erase = [&] { ++begun; };
    api.context.characters = [](std::int64_t account) { return std::optional<std::uint32_t>{static_cast<std::uint32_t>(account)}; };
    api.context.why_still_there = [](std::int64_t) { return std::string{"realm 2: it does not answer"}; };
    api.keys.put(key_of("PLAYER"));
    BOOST_TEST(api.error("account.erase", {{"name", "player"}}) == "invalid_argument");
    BOOST_TEST(api.error("account.erase", {{"name", "player"}, {"yes", false}}) == "invalid_argument");
    BOOST_TEST(api.error("account.empty_trash", {{"yes", false}}) == "invalid_argument");
    BOOST_TEST(!api.account("PLAYER")->deleted);
    BOOST_TEST(begun == 0);

    BOOST_TEST(api.ok("account.erase", {{"name", "player"}, {"yes", true}}).at("erasing").as_bool()); // not in the trash before
    BOOST_TEST(begun == 1);
    BOOST_TEST(!api.keys.find("PLAYER", start_time).has_value());
    BOOST_TEST(api.account("PLAYER")->deleted);
    BOOST_TEST(api.error("account.restore", {{"name", "player"}}) == "conflict");
    BOOST_TEST(field(api.ok("account.show", {{"name", "player"}}), "still_there") == "realm 2: it does not answer");

    for (auto const* name : {"gm", "totp"})
        api.ok("account.delete", {{"name", name}});
    auto const trash = api.ok("account.list", {{"only", "trash"}});
    BOOST_TEST(trash.at("total").as_int64() == 3);
    BOOST_TEST(trash.at("to_empty").at("accounts").as_int64() == 2);
    BOOST_TEST(trash.at("to_empty").at("characters").as_int64() == gm_id + totp_id);
    BOOST_TEST(api.error("account.empty_trash", {{"yes", true}, {"count", 1}}) == "conflict"); // one more since it was looked at
    BOOST_TEST(api.value("SELECT count(*) FROM account WHERE is_erasing = 1") == 1);
    BOOST_TEST(api.ok("account.empty_trash", {{"yes", true}, {"count", 2}}).at("accounts").as_int64() == 2);
    BOOST_TEST(begun == 2);
    BOOST_TEST(api.value("SELECT count(*) FROM account WHERE is_erasing = 1") == 3);
    BOOST_TEST(api.ok("account.empty_trash", {{"yes", true}}).at("accounts").as_int64() == 0);
}

BOOST_AUTO_TEST_CASE(set_fields)
{
    Api api;
    auto out = api.ok("account.set", {{"name", "player"}, {"gm", 3}, {"clients", "classic,wotlk"},
                                         {"email", "p@example.org"}, {"flags", 4294967295}});
    BOOST_TEST(out.at("gm").as_int64() == 3);
    BOOST_TEST(json::serialize(out.at("clients")) == R"(["classic","wotlk"])");
    BOOST_TEST(field(out, "email") == "p@example.org");
    BOOST_TEST(out.at("flags").as_int64() == 4294967295);
    BOOST_TEST(api.account("PLAYER")->gm_level == 3); // the login sees it at once
    BOOST_TEST(!api.account("PLAYER")->clients.allows_build(8606));
    BOOST_TEST(api.account("PLAYER")->clients.allows_build(5875));
    out = api.ok("account.set", {{"name", "player"}, {"email", "p@example.org"}});
    BOOST_TEST(out.at("clients").as_array().size() == 2U); // not named: not changed
    out = api.ok("account.set", {{"name", "player"}, {"clients", "any"}});
    BOOST_TEST(json::serialize(out.at("clients")) == R"(["any"])");
    BOOST_TEST(api.account("PLAYER")->clients.any());

    out = api.ok("account.set", {{"name", "player"}, {"mute", "2h"}});
    BOOST_TEST(out.at("mute_until").as_int64() == start_time + 7200);
    BOOST_TEST(out.at("muted").as_bool());
    out = api.ok("account.set", {{"name", "player"}, {"mute", "off"}});
    BOOST_TEST(out.at("mute_until").is_null());
    out = api.ok("account.set", {{"name", "player"}, {"mute_until", start_time + 5}});
    BOOST_TEST(out.at("mute_until").as_int64() == start_time + 5);
    out = api.ok("account.set", {{"name", "player"}, {"mute_until", 0}});
    BOOST_TEST(out.at("mute_until").is_null());
    BOOST_TEST(api.error("account.set", {{"name", "player"}, {"mute", "2h"}, {"mute_until", 5}}) == "invalid_argument");
    BOOST_TEST(api.error("account.set", {{"name", "player"}, {"mute", "permanent"}}) == "invalid_argument");
    BOOST_TEST(api.error("account.set", {{"name", "player"}}) == "invalid_argument"); // nothing to change
    BOOST_TEST(api.error("account.set", {{"name", "nobody"}, {"gm", 1}}) == "not_found");
}

BOOST_AUTO_TEST_CASE(lock_to_an_address)
{
    Api api;
    // Never logged in: no address to lock to, and nothing is changed.
    BOOST_TEST(api.error("account.set", {{"name", "gm"}, {"locked", true}}) == "invalid_argument");
    BOOST_TEST(api.value("SELECT is_locked FROM account WHERE account_id = 2") == 0);
    BOOST_TEST(api.error("account.set", {{"name", "gm"}, {"locked_ip", "999.1.1.1"}}) == "invalid_argument");

    // Locked to the address of its last login by default.
    BOOST_REQUIRE(api.db.exec("INSERT INTO account_logon (account_id, ip, logged_at) VALUES (2, '10.0.0.1', 1), "
                              "(2, '10.0.0.2', 2)")
                      .has_value());
    auto out = api.ok("account.set", {{"name", "gm"}, {"locked", true}});
    BOOST_TEST(out.at("locked").as_bool());
    BOOST_TEST(field(out, "locked_ip") == "10.0.0.2");
    auto const account = api.account("GM");
    BOOST_TEST(account->ip_locked);
    BOOST_TEST(account->locked_ip == "10.0.0.2");

    // Or to a given one (normalised as the login compares addresses).
    out = api.ok("account.set", {{"name", "gm"}, {"locked_ip", "::ffff:192.168.1.9"}});
    BOOST_TEST(field(out, "locked_ip") == "192.168.1.9");
    // Not unaddressed while locked; fine once unlocked.
    BOOST_TEST(api.error("account.set", {{"name", "gm"}, {"locked_ip", ""}}) == "invalid_argument");
    out = api.ok("account.set", {{"name", "gm"}, {"locked", false}, {"locked_ip", ""}});
    BOOST_TEST(!out.at("locked").as_bool());
}

// What the page of an account shows: where it came from, what it was forbidden, who else came from there.
BOOST_AUTO_TEST_CASE(the_history_of_an_account)
{
    Api api;
    auto none = api.ok("account.history", {{"name", "player"}});
    for (std::string const key : {"logons", "bans", "others"})
        BOOST_TEST(none.at(key).as_array().empty(), key);
    BOOST_TEST(none.at("logons_total").as_int64() == 0);
    BOOST_TEST(api.error("account.history", {{"name", "nobody"}}) == "not_found");

    for (auto const& [ip, at, build] : {std::tuple{"10.0.0.1", 5, 0}, {"10.0.0.2", 7, 8606}, {"10.0.0.1", 9, 12340}, {"10.0.0.1", 9, 5875}})
        BOOST_REQUIRE(db::add_logon(api.db, player_id, ip, at, static_cast<std::uint16_t>(build)).has_value());
    // The other came from both, the last time from the second; a third one from elsewhere.
    BOOST_REQUIRE(db::add_logon(api.db, gm_id, "10.0.0.1", 6).has_value());
    BOOST_REQUIRE(db::add_logon(api.db, gm_id, "10.0.0.2", 8).has_value());
    BOOST_REQUIRE(db::add_logon(api.db, gm_id, "10.0.0.3", 20).has_value());
    auto const totp = api.ok("account.show", {{"name", "totp"}}).at("id").as_int64();
    BOOST_REQUIRE(db::add_logon(api.db, totp, "10.0.0.3", 21).has_value());
    api.ok("ban.account", {{"name", "player"}, {"duration", "1d"}, {"reason", "first"}});
    api.ok("ban.lift", {{"kind", "account"}, {"target", "player"}});
    api.ok("ban.account", {{"name", "player"}, {"duration", "permanent"}, {"reason", "second"}});

    auto const past = api.ok("account.history", {{"name", "Player"}});
    BOOST_TEST(past.at("logons_total").as_int64() == 4);
    std::string logons;
    for (auto const& one : past.at("logons").as_array())
        logons += std::format("{} {} {}; ", one.at("at").as_int64(), std::string_view{one.at("ip").as_string()}, std::string_view{one.at("client").as_string()});
    BOOST_TEST(logons == "9 10.0.0.1 classic; 9 10.0.0.1 wotlk; 7 10.0.0.2 tbc; 5 10.0.0.1 ; ");
    BOOST_TEST(past.at("bans_total").as_int64() == 2);
    auto const& bans = past.at("bans").as_array();
    BOOST_TEST_REQUIRE(bans.size() == 2U);
    BOOST_TEST(bans[0].at("reason").as_string() == "second");
    BOOST_TEST(bans[0].at("active").as_bool());
    BOOST_TEST(bans[0].at("lifted_at").is_null());
    BOOST_TEST(!bans[1].at("active").as_bool());
    BOOST_TEST(!bans[1].at("lifted_at").is_null());
    auto const& others = past.at("others").as_array();
    BOOST_TEST_REQUIRE(others.size() == 1U);
    BOOST_TEST(others[0].at("id").as_int64() == gm_id);
    BOOST_TEST(others[0].at("ip").as_string() == "10.0.0.2");
    BOOST_TEST(others[0].at("at").as_int64() == 8);
    BOOST_TEST(!others[0].at("banned").as_bool());
    BOOST_TEST(!others[0].at("deleted").as_bool());

    auto const of_gm = api.ok("account.history", {{"name", "gm"}}).at("others").as_array();
    BOOST_TEST_REQUIRE(of_gm.size() == 2U);
    BOOST_TEST(of_gm[0].at("id").as_int64() == totp); // the last who came
    BOOST_TEST(of_gm[1].at("banned").as_bool());

    auto const row = api.ok("account.list", {{"pattern", "player"}}).at("accounts").at(0);
    BOOST_TEST(row.at("last_ip").as_string() == "10.0.0.1");
    BOOST_TEST(row.at("last_logon_at").as_int64() == 9);
}

BOOST_AUTO_TEST_CASE(show_and_list)
{
    Api api;
    auto const player = api.ok("account.show", {{"name", "Player"}});
    BOOST_TEST(player.at("id").as_int64() == player_id);
    BOOST_TEST(player.at("last_logon").is_null());
    BOOST_TEST(!player.contains("salt"));
    BOOST_TEST(!player.contains("verifier"));
    BOOST_TEST(!player.contains("totp_secret")); // only whether there is one
    BOOST_TEST(api.ok("account.show", {{"name", "totp"}}).at("totp").as_bool());
    auto const banned = api.ok("account.show", {{"name", "banned"}});
    BOOST_TEST(banned.at("banned").as_bool());
    BOOST_TEST(banned.at("bans").as_array()[0].at("expires_at").is_null());
    BOOST_TEST(api.error("account.show", {{"name", "nobody"}}) == "not_found");

    auto list = api.ok("account.list");
    BOOST_TEST(list.at("total").as_int64() == 9);
    BOOST_TEST(list.at("accounts").as_array().size() == 9u);
    list = api.ok("account.list", {{"pattern", "admin"}});
    BOOST_TEST(list.at("total").as_int64() == 1);
    BOOST_TEST(list.at("accounts").as_array()[0].at("name").as_string() == "ADMINISTRATOR");
    list = api.ok("account.list", {{"pattern", "?????"}}); // five letters exactly
    BOOST_TEST(list.at("total").as_int64() == 2);           // BRUTE, RESET
    list = api.ok("account.list", {{"limit", 2}, {"offset", 3}});
    BOOST_TEST(list.at("total").as_int64() == 9);
    BOOST_REQUIRE(list.at("accounts").as_array().size() == 2u);
    BOOST_TEST(list.at("accounts").as_array()[0].at("id").as_int64() == 4);
    BOOST_TEST(list.at("accounts").as_array()[1].at("banned").as_bool()); // BANNED

    // Some of them only: as many as the whole list shows.
    (void)api.ok("account.set", {{"name", "brute"}, {"gm", 2}, {"mute", "2h"}});
    list = api.ok("account.list");
    std::size_t gms = 0;
    std::size_t bans = 0;
    for (auto const& one : list.at("accounts").as_array())
    {
        gms += one.at("gm").as_int64() > 0 ? 1U : 0U;
        bans += one.at("banned").as_bool() ? 1U : 0U;
        BOOST_TEST(one.at("muted").as_bool() == (one.at("name").as_string() == "BRUTE" || api.ok("account.show", {{"name", one.at("name")}}).at("muted").as_bool()));
    }
    BOOST_TEST_REQUIRE(gms > 0U);
    BOOST_TEST_REQUIRE(bans > 0U);
    BOOST_TEST_REQUIRE(bans < 9U);
    for (auto const& [only, count, key] : {std::tuple{"gm", gms, "gm"}, std::tuple{"banned", bans, "banned"}})
    {
        list = api.ok("account.list", {{"only", only}});
        BOOST_TEST(list.at("total").to_number<std::size_t>() == count);
        BOOST_TEST_REQUIRE(list.at("accounts").as_array().size() == count);
        for (auto const& one : list.at("accounts").as_array())
            BOOST_TEST((one.at(key) != false && one.at(key) != 0), key);
    }
    BOOST_TEST(api.ok("account.list", {{"only", "gm"}, {"pattern", "brute"}}).at("total").as_int64() == 1);
    // How many of each there are, whatever is asked for.
    list = api.ok("account.list", {{"only", "gm"}, {"pattern", "nobody like this"}});
    BOOST_TEST(list.at("total").as_int64() == 0);
    auto const& counts = list.at("counts");
    BOOST_TEST(counts.at("all").as_int64() == 9);
    BOOST_TEST(counts.at("gm").to_number<std::size_t>() == gms);
    BOOST_TEST(counts.at("banned").to_number<std::size_t>() == bans);
    BOOST_TEST(counts.at("trash").as_int64() == 0);
    BOOST_TEST(counts.at("ips").to_number<std::size_t>() == api.ok("ban.list", {{"kind", "ip"}}).at("ips").as_array().size());
}

BOOST_AUTO_TEST_CASE(authenticator)
{
    Api api;
    auto const enabled = api.ok("account.totp", {{"name", "player"}, {"enable", true}});
    auto const secret = field(enabled, "secret");
    BOOST_TEST(secret.size() == 32u);
    auto const key = crypto::base32_decode(secret);
    BOOST_REQUIRE(key.has_value());
    BOOST_TEST(key->size() == 20u);
    BOOST_TEST(field(enabled, "uri") ==
               "otpauth://totp/CMaNGOS:PLAYER?secret=" + secret + "&issuer=CMaNGOS&algorithm=SHA1&digits=6&period=30");
    BOOST_TEST(api.account("PLAYER")->totp_secret == secret);
    // Never replaced silently: the authenticator already scanned would stop working.
    BOOST_TEST(api.error("account.totp", {{"name", "player"}, {"enable", true}}) == "conflict");
    BOOST_TEST(api.account("PLAYER")->totp_secret == secret);

    BOOST_TEST(!api.ok("account.totp", {{"name", "player"}, {"enable", false}}).at("totp").as_bool());
    BOOST_TEST(api.account("PLAYER")->totp_secret.empty());
    BOOST_TEST(api.error("account.totp", {{"name", "player"}, {"enable", false}}) == "conflict");

    api.ok("setting.set", {{"key", "account.totp_issuer"}, {"value", "My Realm & Co"}});
    auto const again = api.ok("account.totp", {{"name", "player"}, {"enable", true}});
    BOOST_TEST(field(again, "uri").starts_with("otpauth://totp/My%20Realm%20%26%20Co:PLAYER?secret="));
    BOOST_TEST(field(again, "secret") != secret);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(api_bans)

BOOST_AUTO_TEST_CASE(account_bans)
{
    Api api;
    auto const ban = api.ok("ban.account", {{"name", "player"}, {"duration", "1d"}, {"reason", "spam"}});
    BOOST_TEST(ban.at("expires_at").as_int64() == start_time + 86400);
    BOOST_TEST(field(ban, "author") == "tester");
    auto account = api.account("PLAYER");
    BOOST_REQUIRE(account->bans.size() == 1u); // the login refuses it now
    BOOST_TEST(account->bans[0].expires_at.value() == start_time + 86400);

    auto const permanent = api.ok("ban.account", {{"name", "player"}, {"duration", "permanent"}});
    BOOST_TEST(permanent.at("expires_at").is_null());
    BOOST_TEST(api.account("PLAYER")->bans.size() == 2u);

    auto list = api.ok("ban.list", {{"kind", "account"}});
    BOOST_TEST(!list.contains("ips"));
    BOOST_TEST(list.at("accounts").as_array().size() == 4u); // BANNED, SUSPENDED and these two

    BOOST_REQUIRE(api.db.exec("UPDATE account SET failed_logins = 2 WHERE account_id = 1").has_value());
    auto const lifted = api.ok("ban.lift", {{"kind", "account"}, {"target", "player"}});
    BOOST_TEST(lifted.at("lifted").as_int64() == 2);
    BOOST_TEST(api.account("PLAYER")->bans.empty());
    BOOST_TEST(api.value("SELECT failed_logins FROM account WHERE account_id = 1") == 0);
    BOOST_TEST(api.value("SELECT count(*) FROM account_ban WHERE account_id = 1 AND lifted_at = " +
                         std::to_string(start_time) + " AND lifted_by = 'tester'") == 2);
    BOOST_TEST(api.error("ban.lift", {{"kind", "account"}, {"target", "player"}}) == "not_found");
    BOOST_TEST(api.error("ban.account", {{"name", "nobody"}, {"duration", "1h"}}) == "not_found");

    // History: the lifted ones too, newest first.
    list = api.ok("ban.list", {{"kind", "account"}, {"history", true}});
    auto const& rows = list.at("accounts").as_array();
    BOOST_TEST(rows.size() == 4u);
    BOOST_TEST(rows[0].at("active").as_bool() == false);
    BOOST_TEST(rows[0].at("lifted_by").as_string() == "tester");

    // An expired ban is not in force (SUSPENDED's ends after ten years).
    api.clock.advance(std::int64_t{86400} * 366 * 11);
    BOOST_TEST(api.ok("ban.list", {{"kind", "account"}}).at("accounts").as_array().size() == 1u); // BANNED
}

BOOST_AUTO_TEST_CASE(ip_bans)
{
    Api api;
    StoredAccounts accounts{api.db};
    auto const ban = api.ok("ban.ip", {{"ip", "::ffff:10.1.2.3"}, {"duration", 3600}, {"reason", "flood"}});
    BOOST_TEST(field(ban, "ip") == "10.1.2.3");
    BOOST_TEST(accounts.is_ip_banned("10.1.2.3", start_time).value());
    BOOST_TEST(!accounts.is_ip_banned("10.1.2.3", start_time + 3600).value());
    // A new ban of the same address replaces the old one.
    api.ok("ban.ip", {{"ip", "10.1.2.3"}, {"duration", "permanent"}});
    BOOST_TEST(accounts.is_ip_banned("10.1.2.3", start_time + 999999).value());
    api.ok("ban.ip", {{"ip", "2001:db8::1"}, {"duration", "1w"}});

    auto const list = api.ok("ban.list", {{"kind", "ip"}});
    BOOST_TEST(!list.contains("accounts"));
    BOOST_TEST(list.at("ips").as_array().size() == 2u);

    BOOST_TEST(api.ok("ban.lift", {{"kind", "ip"}, {"target", "10.1.2.3"}}).at("lifted").as_int64() == 1);
    BOOST_TEST(!accounts.is_ip_banned("10.1.2.3", start_time).value());
    BOOST_TEST(api.error("ban.lift", {{"kind", "ip"}, {"target", "10.1.2.3"}}) == "not_found");
    BOOST_TEST(api.error("ban.ip", {{"ip", "10.1.2"}, {"duration", "1h"}}) == "invalid_argument");
    BOOST_TEST(api.error("ban.ip", {{"ip", "host.example"}, {"duration", "1h"}}) == "invalid_argument");
    BOOST_TEST(api.error("ban.lift", {{"kind", "ip"}, {"target", "nope"}}) == "invalid_argument");
}

// Who has an IPv6 address has 2^64 of them: a ban closes them all, and is lifted by any of them, or as the list shows it.
BOOST_AUTO_TEST_CASE(an_ipv6_ban_closes_the_whole_range_of_its_owner)
{
    Api api;
    StoredAccounts accounts{api.db};
    auto const banned = [&](std::string_view ip) { return accounts.is_ip_banned(ip, start_time).value(); };
    BOOST_TEST(field(api.ok("ban.ip", {{"ip", "2001:db8:1:2::1"}, {"duration", "1h"}}), "ip") == "2001:db8:1:2::/64");
    BOOST_TEST(banned("2001:db8:1:2::1"));
    BOOST_TEST(banned("2001:db8:1:2:ffff:1::9"));
    BOOST_TEST(!banned("2001:db8:1:3::1"));
    api.ok("ban.ip", {{"ip", "2001:db8:1:2::77"}, {"duration", "2h"}}); // the same range: one ban
    BOOST_TEST(api.ok("ban.list", {{"kind", "ip"}}).at("ips").as_array().size() == 1u);
    api.ok("ban.lift", {{"kind", "ip"}, {"target", "2001:db8:1:2::5"}});
    BOOST_TEST(!banned("2001:db8:1:2::1"));
    api.ok("ban.ip", {{"ip", "2001:db8:1:2::/64"}, {"duration", "1h"}});
    BOOST_TEST(banned("2001:db8:1:2::1"));
    api.ok("ban.lift", {{"kind", "ip"}, {"target", "2001:db8:1:2::/64"}});
    BOOST_TEST(!banned("2001:db8:1:2::1"));
    // This machine is one address, and a range is IPv6's only.
    BOOST_TEST(field(api.ok("ban.ip", {{"ip", "::1"}, {"duration", "1h"}}), "ip") == "::1");
    BOOST_TEST(api.error("ban.ip", {{"ip", "10.1.2.3/64"}, {"duration", "1h"}}) == "invalid_argument");
    // One banned alone, by an older version: still closed, still lifted.
    BOOST_REQUIRE(api.db.exec("INSERT INTO ip_ban (ip, created_at) VALUES ('2001:db8:9::1', 0)").has_value());
    BOOST_TEST(banned("2001:db8:9::1"));
    BOOST_TEST(!banned("2001:db8:9::2"));
    api.ok("ban.lift", {{"kind", "ip"}, {"target", "2001:db8:9::1"}});
    BOOST_TEST(!banned("2001:db8:9::1"));
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(api_realms)

BOOST_AUTO_TEST_CASE(create_set_list_delete)
{
    Api api;
    StoredRealms realms{api.db};
    auto const created = api.ok("realm.create", {{"name", "New Realm"}, {"type", "pvp"}, {"expansion", "tbc"},
                                                    {"online", true}, {"port", 8090}, {"builds", " 8606 "}});
    BOOST_TEST(created.at("id").as_int64() == 5);
    BOOST_TEST(created.at("type").as_int64() == 1);
    BOOST_TEST(field(created, "builds") == "8606");
    BOOST_TEST(field(created, "address") == "127.0.0.1"); // the schema's default
    BOOST_TEST(created.at("timezone").as_int64() == 1);
    // The login lists it at once.
    auto const listed = realms.realms();
    BOOST_REQUIRE(listed.size() == 5u);
    BOOST_TEST(listed[4].name == "New Realm");
    BOOST_TEST(listed[4].address == "127.0.0.1:8090");
    BOOST_TEST(listed[4].online);

    auto const chosen = api.ok("realm.create", {{"name", "Two Hundred"}, {"id", 200}, {"expansion", 0}});
    BOOST_TEST(chosen.at("id").as_int64() == 200);
    BOOST_TEST(chosen.at("served_builds").as_array().size() == 3u); // 5875 6005 6141
    // With a name alone, a realm a 3.3.5a client can use.
    auto const plain = api.ok("realm.create", {{"name", "Six"}});
    BOOST_TEST(plain.at("id").as_int64() == 6);
    BOOST_TEST(plain.at("expansion").as_int64() == 2);
    BOOST_TEST(json::serialize(plain.at("served_builds")) == "[12340]");
    BOOST_TEST(plain.at("online").as_bool());

    BOOST_TEST(api.error("realm.create", {{"name", "new realm"}}) == "conflict");    // names ignore case
    BOOST_TEST(api.error("realm.create", {{"name", "Other"}, {"id", 200}}) == "conflict");
    BOOST_TEST(api.error("realm.create", {{"name", "123"}}) == "invalid_argument"); // would read as an id
    BOOST_TEST(api.error("realm.create", {{"name", " Padded"}}) == "invalid_argument");
    BOOST_TEST(api.error("realm.create", {{"name", "Bad"}, {"builds", "1234"}}) == "invalid_argument");
    BOOST_TEST(api.error("realm.create", {{"name", "Bad"}, {"builds", "8606,12340"}}) == "invalid_argument");
    BOOST_TEST(api.error("realm.create", {{"name", "Bad"}, {"address", "1.2.3.4:8085"}}) == "invalid_argument");
    BOOST_TEST(api.value("SELECT count(*) FROM realm WHERE name = 'Bad'") == 0); // rolled back

    // By id or by name, any case.
    auto set = api.ok("realm.set", {{"realm", "new realm"}, {"online", false}, {"allowed_security", 2}});
    BOOST_TEST(!set.at("online").as_bool());
    BOOST_TEST(set.at("allowed_security").as_int64() == 2);
    set = api.ok("realm.set", {{"realm", "5"}, {"name", "Renamed"}, {"address", "game.example.org"}});
    BOOST_TEST(field(set, "name") == "Renamed");
    BOOST_TEST(realms.realms()[4].address == "game.example.org:8090");
    BOOST_TEST(api.error("realm.set", {{"realm", "renamed"}, {"name", "orchard"}}) == "conflict");
    BOOST_TEST(api.error("realm.set", {{"realm", "renamed"}}) == "invalid_argument");
    BOOST_TEST(api.error("realm.set", {{"realm", "nowhere"}, {"online", true}}) == "not_found");
    BOOST_TEST(api.error("realm.set", {{"realm", "77"}, {"online", true}}) == "not_found");

    auto const list = api.ok("realm.list");
    BOOST_TEST(list.at("realms").as_array().size() == 7u);

    auto const deleted = api.ok("realm.delete", {{"realm", "Renamed"}});
    BOOST_TEST(deleted.at("id").as_int64() == 5);
    BOOST_TEST(realms.realms().size() == 6u);
    BOOST_TEST(api.error("realm.delete", {{"realm", "Renamed"}}) == "not_found");
    BOOST_TEST(api.ok("realm.delete", {{"realm", "orchard"}}).at("id").as_int64() == orchard_id);
}

// Over 31 characters with its port, the clients drop the whole realm list.
BOOST_AUTO_TEST_CASE(an_address_the_clients_can_read)
{
    Api api;
    std::string const longest(26, 'a'); // with ":8085": 31
    BOOST_TEST(field(api.ok("realm.create", {{"name", "Fits"}, {"address", longest}}), "address") == longest);
    auto const refused = api.run("realm.create", {{"name", "Long"}, {"address", longest + "a"}});
    BOOST_REQUIRE(!refused.has_value());
    BOOST_TEST(refused.error().code == "invalid_argument");
    BOOST_TEST(refused.error().message.contains("is 32 characters long with its port, 31 at most"), refused.error().message);
    BOOST_TEST(api.value("SELECT count(*) FROM realm WHERE name = 'Long'") == 0);
    // Whichever of the two changes.
    BOOST_TEST(api.error("realm.set", {{"realm", "fits"}, {"port", 18085}}) == "invalid_argument");
    BOOST_TEST(api.value("SELECT port FROM realm WHERE name = 'Fits'") == 8085);
    BOOST_TEST(api.error("realm.set", {{"realm", "fits"}, {"address", longest + "a"}}) == "invalid_argument");
    api.ok("realm.set", {{"realm", "fits"}, {"address", longest + "a"}, {"port", 885}});
    api.ok("realm.set", {{"realm", "fits"}, {"port", 1}});
}

// Its lines as they are typed, or sent by a program; empty takes it away.
BOOST_AUTO_TEST_CASE(the_message_of_the_day_of_a_realm)
{
    Api api;
    auto const set = [&](std::string const& text) { return field(api.ok("realm.set", {{"realm", "orchard"}, {"motd", text}}), "motd"); };
    BOOST_TEST(set("  Welcome!\r\n\n|cffff0000Have fun|r, \xC3\xA9t\xC3\xA9 @ home \n") == "Welcome!\n\n|cffff0000Have fun|r, \xC3\xA9t\xC3\xA9 @ home");
    auto const listed = [&] { return field(api.ok("realm.list").at("realms").as_array().at(0).as_object(), "motd"); };
    BOOST_TEST(listed().starts_with("Welcome!"));
    for (auto const& wrong : {std::string("a\tb"), std::string("a\x1B[1m"), std::string("a\0b", 3), std::string("\xFF"), std::string(1025, 'a')})
        BOOST_TEST(api.error("realm.set", {{"realm", "orchard"}, {"motd", wrong}}) == "invalid_argument");
    BOOST_TEST(listed().starts_with("Welcome!"));
    BOOST_TEST(set(std::string(1024, 'a')).size() == 1024U);
    BOOST_TEST(set(" \n ").empty());
    BOOST_TEST(field(api.ok("realm.create", {{"name", "Greeted"}, {"motd", "Hello"}}), "motd") == "Hello");
    // A word of welcome with its name when nothing is said, none when it is said so.
    BOOST_TEST(field(api.ok("realm.create", {{"name", "Silent"}, {"motd", ""}}), "motd").empty());
    BOOST_TEST(field(api.ok("realm.create", {{"name", "Lilac"}}), "motd").starts_with("Welcome to the CMaNGOS v2 server, Lilac.\n"));
}

// A client changes these names, then does not find the realm by what is left.
BOOST_AUTO_TEST_CASE(a_name_the_clients_keep)
{
    Api api;
    for (char const c : std::string_view{R"("*/:<>?\|)"})
        BOOST_TEST(api.error("realm.create", {{"name", std::string{"A"} + c + "B"}}) == "invalid_argument", c);
    for (char const* name : {"Name.", "Name ", "Name. .", " Name", "...", "a:"})
        BOOST_TEST(api.error("realm.set", {{"realm", "orchard"}, {"name", name}}) == "invalid_argument", name);
    BOOST_TEST(field(api.ok("realm.set", {{"realm", "orchard"}, {"name", "St. John's (PvP) #1"}}), "name") == "St. John's (PvP) #1");
    BOOST_TEST(api.error("realm.create", {{"name", "ST. JOHN'S (PVP) #1"}}) == "conflict");
}

// For all the realms or for one, by its name or its number; the original stays beside.
BOOST_AUTO_TEST_CASE(the_rules_of_the_game)
{
    Api api;
    json::object const distance{{"name", "duel.leave_distance"}};
    auto const with = [&](std::string_view key, std::string_view value) {
        auto out = distance;
        out[key] = value;
        return out;
    };
    auto const value_for = [&](std::string_view realm) { return api.ok("rule.show", with("realm", realm)).at("value").as_int64(); };
    BOOST_TEST(api.ok("rule.list").at("rules").as_array().size() == rules::all.size());
    BOOST_TEST(api.ok("rule.list", {{"begins", "duel.r"}}).at("rules").as_array().size() == 2U);
    BOOST_TEST(api.ok("rule.set", with("value", "100")).at("value").as_int64() == 100);
    auto for_one = with("value", "72.5");
    for_one["realm"] = "ORCHARD";
    BOOST_TEST(api.ok("rule.set", for_one).at("value").as_string() == "72.5");
    BOOST_TEST(api.ok("rule.show", with("realm", "1")).at("value").as_string() == "72.5");
    BOOST_TEST(value_for("3") == 100);
    auto const shown = api.ok("rule.show", distance);
    BOOST_TEST(shown.at("original").as_int64() == 50);
    BOOST_TEST(shown.at("changes").as_array().size() == 2U);
    // As a program asks for them.
    auto const detailed = api.ok("rule.list", {{"realm", "1"}, {"details", true}, {"begins", "duel.leave"}}).at("rules").as_array().at(0).as_object();
    BOOST_TEST(detailed.at("value").as_string() == "72.5");
    BOOST_TEST((detailed.at("min").as_int64() == 5 && detailed.at("max").as_int64() == 500));
    BOOST_TEST(detailed.at("changes").as_array().size() == 2U);
    BOOST_TEST(detailed.at("changes").as_array().at(1).as_object().at("realm").as_int64() == 1);
    BOOST_TEST(!api.ok("rule.list").at("rules").as_array().at(0).as_object().contains("changes"));
    BOOST_TEST(api.ok("rule.reset", with("realm", "1")).at("value").as_int64() == 100);
    // A realm goes with what was changed for it: its number may be another's.
    for_one["realm"] = "3";
    api.ok("rule.set", for_one);
    api.ok("realm.delete", {{"realm", "3"}});
    BOOST_TEST(api.error("rule.show", with("realm", "3")) == "not_found");
    api.ok("realm.create", {{"name", "Another"}, {"id", 3}});
    BOOST_TEST(value_for("3") == 100);
    BOOST_TEST(api.ok("rule.reset", distance).at("value").as_int64() == 50);
    BOOST_TEST(api.ok("rule.show", distance).at("changes").as_array().empty());
    for (std::string const wrong : {"4", "501", "far", "", " 60", "1e999", "nan"})
        BOOST_TEST(api.error("rule.set", with("value", wrong)) == "invalid_argument", wrong);
    BOOST_TEST(api.error("rule.show", {{"name", "no.such"}}) == "not_found");
    BOOST_TEST(api.error("rule.set", {{"name", "duel.leave_distance"}, {"value", "60"}, {"realm", "nowhere"}}) == "not_found");
}

namespace
{

// The commands of the rules that are tables, as somebody types them.
struct Tables : Api
{
    static json::object cell(std::string_view table, std::string_view row, std::string_view column = {}, std::string_view realm = {})
    {
        json::object out{{"table", table}, {"row", row}};
        if (!column.empty())
            out["column"] = column;
        if (!realm.empty())
            out["realm"] = realm;
        return out;
    }
    static json::object with(json::object args, std::string_view name, json::value value)
    {
        args[name] = std::move(value);
        return args;
    }
    json::object set(std::string_view table, std::string_view row, std::string_view column, std::string_view value, std::string_view realm = {})
    {
        return ok("rule.cell.set", with(cell(table, row, column, realm), "value", json::value(value)));
    }
    std::string refused(std::string_view table, std::string_view row, std::string_view column, std::string_view value, std::string_view realm = {})
    {
        return error("rule.cell.set", with(cell(table, row, column, realm), "value", json::value(value)));
    }
    json::object row(std::string_view table, std::string_view wanted, std::string_view realm = {})
    {
        auto const rows = ok("rule.rows", cell(table, wanted, {}, realm)).at("rows").as_array();
        BOOST_REQUIRE(rows.size() == 1U);
        return rows.at(0).as_object();
    }
    std::int64_t takes(std::string_view realm = {}, std::string_view wanted = "1/10") { return row("experience", wanted, realm).at("experience").as_int64(); }
    std::int64_t written() { return value("SELECT count(*) FROM rule_change"); }
};

std::int64_t original_experience(link::Expansion version, std::uint8_t level) { return rules::original_game(version).base->experience(level); }

} // namespace

// One value of one row, for all the realms or for one, which comes first; the original comes back.
BOOST_FIXTURE_TEST_CASE(a_value_of_a_table_of_the_rules, Tables)
{
    auto const original = original_experience(link::Expansion::tbc, 10);
    BOOST_TEST(takes() == original);
    auto const answer = set("experience", "1/10", "experience", "5000");
    BOOST_TEST(answer.at("table").as_string() == "experience");
    BOOST_TEST(answer.at("row").as_string() == "1/10");
    BOOST_TEST(answer.at("experience").as_int64() == 5000);
    BOOST_TEST((answer.at("original") == json::array{original}));
    BOOST_TEST((answer.at("changed") == json::array{"experience"}));
    BOOST_TEST(set("experience", "1/010", "experience", "3000", "ORCHARD").at("row").as_string() == "1/10"); // the same row, however it is typed
    BOOST_TEST(takes("1") == 3000);
    BOOST_TEST(takes("4") == 5000); // the other realm of that game
    BOOST_TEST(takes() == 5000);
    set("experience", "1/10", "experience", "6000"); // for all, and last: that realm keeps its own
    BOOST_TEST(takes("Orchard") == 3000);
    BOOST_TEST(takes("4") == 6000);
    BOOST_TEST(takes({}, "0/10") == original_experience(link::Expansion::classic, 10)); // nothing of the other games, nor of the other levels
    BOOST_TEST(takes({}, "1/11") == original_experience(link::Expansion::tbc, 11));
    // Who, and for whom.
    auto const for_one = row("experience", "1/10", "4").at("changes").as_array();
    BOOST_TEST_REQUIRE(for_one.size() == 1U);
    BOOST_TEST(for_one.at(0).at("by").as_string() == "administrator tester");
    BOOST_TEST(for_one.at(0).at("at").as_int64() == start_time);
    BOOST_TEST(row("experience", "1/10").at("changes").as_array().size() == 2U);
    // Told to who plays by them: what the login service has in its memory.
    db::begin_tracking();
    auto const back = ok("rule.cell.reset", cell("experience", "1/10", "experience", "1"));
    auto const noted = db::end_tracking(db, start_time).value();
    BOOST_TEST_REQUIRE(noted.rules.has_value());
    BOOST_TEST(noted.rules->size() == 1U);
    BOOST_TEST(back.at("experience").as_int64() == 6000); // that of all the realms again
    BOOST_TEST(ok("rule.cell.reset", cell("experience", "1/10")).at("experience").as_int64() == original);
    BOOST_TEST(!row("experience", "1/10").contains("changes"));
    BOOST_TEST(written() == 0);
    // Noted too when it is set.
    db::begin_tracking();
    set("experience", "1/10", "experience", "5000");
    BOOST_TEST(db::end_tracking(db, start_time).value().rules.has_value());
}

BOOST_FIXTURE_TEST_CASE(the_tables_of_the_rules_are_listed, Tables)
{
    set("experience", "1/10", "experience", "5000");
    set("experience", "1/11", "experience", "5000", "1");
    set("experience", "1/12", "experience", "5000", "1");
    auto const list = [&](std::string_view realm) { return ok("rule.tables", realm.empty() ? json::object{} : json::object{{"realm", realm}}).at("tables").as_array(); };
    auto const all = list("");
    BOOST_TEST_REQUIRE(all.size() == rules::tables.size());
    for (std::size_t i = 0; i < all.size(); ++i)
    {
        auto const& one = all.at(i).as_object();
        auto const& def = rules::tables.at(i);
        BOOST_TEST(one.at("name").as_string() == def.name);
        BOOST_TEST(one.at("rows").as_int64() == std::ssize(rules::the_originals().at(i)));
        BOOST_TEST(one.at("keys").as_array().size() == def.keys.size());
        BOOST_TEST(one.at("columns").as_array().size() == def.values.size());
        BOOST_TEST(one.at("bounds").as_array().size() == def.values.size());
    }
    BOOST_TEST(all.at(0).at("changes").as_int64() == 1);
    BOOST_TEST(list("1").at(0).at("changes").as_int64() == 2); // its own
    BOOST_TEST(list("2").at(0).at("changes").as_int64() == 0);
    auto const bounds = all.at(0).at("bounds").as_array().at(0).as_object();
    BOOST_TEST((bounds.at("min").as_int64() == 1 && bounds.at("max").as_int64() == 0x7FFFFFFF && bounds.at("whole").as_bool()));
}

// 79 levels, and every table there is, a part at a time.
BOOST_FIXTURE_TEST_CASE(the_rows_of_a_table_of_the_rules, Tables)
{
    auto const levels = ok("rule.rows", {{"table", "experience"}, {"version", "wotlk"}});
    BOOST_TEST(levels.at("total").as_int64() == 79);
    BOOST_TEST(levels.at("rows").as_array().size() == 79U);
    BOOST_TEST(!levels.contains("next"));
    BOOST_TEST(levels.at("rows").as_array().at(9).at("row").as_string() == "2/10"); // in the order of the numbers
    BOOST_TEST(ok("rule.rows", {{"table", "experience"}, {"realm", "2"}}).at("total").as_int64() == 59); // the game it plays
    for (auto const& def : rules::tables)
    {
        std::int64_t offset = 0;
        rules::Rows seen;
        for (bool more = true; more;)
        {
            auto const part = ok("rule.rows", {{"table", def.name}, {"offset", offset}, {"limit", 1000}});
            for (auto const& one : part.at("rows").as_array())
            {
                std::vector<double> values;
                for (auto const& column : def.values)
                {
                    auto const& its = one.at(column.name);
                    // The places are floats, the other reals are not: the text of each is the shortest that gives it back.
                    auto const read = [&](std::string const& text) { return def.table == rules::Table::start_place ? double{std::stof(text)} : std::stod(text); };
                    values.push_back(its.is_string() ? read(std::string{its.as_string()}) : static_cast<double>(its.as_int64()));
                }
                BOOST_TEST_REQUIRE(seen.emplace(rules::key_of(def, std::string_view{one.at("row").as_string()}).value(), std::move(values)).second);
            }
            more = part.contains("next");
            if (more)
            {
                BOOST_TEST_REQUIRE(part.at("next").as_int64() > offset);
                offset = part.at("next").as_int64();
            }
        }
        BOOST_TEST((seen == rules::the_originals().at(static_cast<std::size_t>(def.table))), def.name);
    }
    // The buttons of the human warriors, then those of nobody.
    auto const bar = ok("rule.rows", {{"table", "start_button"}, {"row", "2/1/1"}});
    BOOST_TEST(bar.at("total").as_int64() == std::ssize(rules::original_game(link::Expansion::wotlk).bars.of(link::Expansion::wotlk, 1, 1)));
    for (auto const& one : bar.at("rows").as_array())
        BOOST_TEST(std::string_view{one.at("row").as_string()}.starts_with("2/1/1/")); // not 2/1/11
    BOOST_TEST(row("start_place", "0/1/1").at("x").as_string() == "-8949.95");
    BOOST_TEST(ok("rule.rows", {{"table", "class_level"}, {"changed", true}}).at("total").as_int64() == 0);
    set("class_level", "2/1/80", "stamina", "200");
    set("class_level", "2/1/80", "health", "9000");
    set("class_level", "2/2/80", "health", "9000", "3");
    BOOST_TEST(ok("rule.rows", {{"table", "class_level"}, {"changed", true}}).at("total").as_int64() == 2);
    BOOST_TEST(ok("rule.rows", {{"table", "class_level"}, {"changed", true}, {"realm", "1"}}).at("total").as_int64() == 0); // it plays another game
    auto const warrior = row("class_level", "2/1/80");
    BOOST_TEST((warrior.at("changed") == json::array{"stamina", "health"}));
    BOOST_TEST(warrior.at("original").as_array().size() == 7U);
}

// An answer is never too long for who reads it, whatever was changed.
BOOST_FIXTURE_TEST_CASE(the_rows_come_in_parts_that_can_be_read, Tables)
{
    BOOST_TEST_REQUIRE(rules::the_originals().at(static_cast<std::size_t>(rules::Table::class_level)).contains(rules::Key{2, 1, 60}));
    std::string sql;
    for (int level = 1; level <= 60; ++level)
        for (int author = 0; author < 200; ++author)
            sql += std::format("{} (0, 'class_level', '2/1/{}', 'mana', 0, '1', 0, '{:a<60}{}', 0)", sql.empty() ? "" : ",", level, "", author);
    BOOST_REQUIRE(db.execute_script("INSERT INTO rule_change (realm_id, table_name, row_key, column_name, multiplies, new_value, author_kind, author, changed_at) VALUES" + sql).has_value());
    std::int64_t offset = 0;
    std::int64_t rows = 0;
    int parts = 0;
    for (bool more = true; more; ++parts)
    {
        auto const part = ok("rule.rows", {{"table", "class_level"}, {"row", "2/1"}, {"offset", offset}});
        BOOST_TEST(json::serialize(part).size() < (std::size_t{1} << 20U) + 1000);
        rows += std::ssize(part.at("rows").as_array());
        more = part.contains("next");
        if (more)
            offset = part.at("next").as_int64();
        BOOST_TEST_REQUIRE((!more || offset == rows));
    }
    BOOST_TEST(rows == 80);
    BOOST_TEST(parts > 1);
}

BOOST_FIXTURE_TEST_CASE(what_makes_no_sense_in_a_table_of_the_rules, Tables)
{
    BOOST_TEST(refused("nothing", "1/10", "experience", "5") == "not_found");
    BOOST_TEST(refused("rule", "xp.rate", "value", "5") == "not_found"); // those have their own commands
    for (std::string const wrong : {"10", "1/10/1", "1/x", "1/", "/10", "1/-1", "-1/10", "tbc/10", "1/10 "})
        BOOST_TEST(refused("experience", wrong, "experience", "5") == "invalid_argument", wrong);
    for (std::string const wrong : {"3/10", "1/70", "1/0", "0/60"}) // no such game; no such level in it
        BOOST_TEST(refused("experience", wrong, "experience", "5") == "not_found", wrong);
    BOOST_TEST(refused("race_bonus", "0/10", "strength", "5") == "not_found"); // no blood elf in 1.12.1
    BOOST_TEST(refused("start_button", "0/1/1/120", "action", "78") == "not_found"); // past the last button of its client
    BOOST_TEST(refused("experience", "1/10", "health", "5") == "not_found");
    BOOST_TEST(refused("class_level", "1/1/10", "Health", "5") == "not_found");
    for (std::string const wrong : {"0", "-5", "2147483648", "1.5", "many", "", "1e999", "nan", " 5"})
        BOOST_TEST(refused("experience", "1/10", "experience", wrong) == "invalid_argument", wrong);
    BOOST_TEST(refused("start_place", "1/1/1", "x", "17067") == "invalid_argument");
    BOOST_TEST(refused("experience", "1/10", "experience", "5", "nowhere") == "not_found");
    BOOST_TEST(refused("experience", "2/10", "experience", "5", "1") == "invalid_argument"); // that realm plays another game
    BOOST_TEST(error("rule.rows", {{"table", "nothing"}}) == "not_found");
    BOOST_TEST(error("rule.rows", cell("experience", "1/99")) == "not_found");
    BOOST_TEST(error("rule.rows", cell("experience", "1/10", {}, "nowhere")) == "not_found");
    BOOST_TEST(error("rule.cell.reset", cell("experience", "1/99")) == "not_found");
    BOOST_TEST(error("rule.cell.reset", cell("experience", "1/10", "health")) == "not_found");
    BOOST_TEST(error("rule.tables", {{"realm", "nowhere"}}) == "not_found");
    BOOST_TEST(written() == 0);
    // Said so that one can do better.
    auto const said = [&](std::string_view row, std::string_view column, std::string_view value) {
        return run("rule.cell.set", with(cell("experience", row, column), "value", json::value(value))).error().message;
    };
    BOOST_TEST(said("1/10", "experience", "1.5") == "value: a whole number from 1 to 2147483647");
    BOOST_TEST(said("10", "experience", "5") == "row: game, level, as 1/10");
    BOOST_TEST(said("1/70", "experience", "5") == "row: no level 70 in experience for that game: 1 to 69");
    BOOST_TEST(said("1/10", "health", "5") == "no such column in experience: experience");
}

// A button more is there once both its values are given; one of the original may be taken out, and comes back.
BOOST_FIXTURE_TEST_CASE(a_row_more_and_a_row_less, Tables)
{
    auto const buttons = [&] { return ok("rule.tables").at("tables").as_array().at(static_cast<std::size_t>(rules::Table::start_button)).at("rows").as_int64(); };
    auto const before = buttons();
    auto const half = set("start_button", "2/1/1/20", "action", "78");
    BOOST_TEST(half.at("state").as_string() == "incomplete");
    BOOST_TEST((half.at("missing") == json::array{"is_item"}));
    BOOST_TEST(half.at("action").is_null());
    BOOST_TEST(buttons() == before);
    BOOST_TEST(row("start_button", "2/1/1/20").at("state").as_string() == "incomplete"); // seen, although it is not there
    auto const whole = set("start_button", "2/1/1/20", "is_item", "0");
    BOOST_TEST(whole.at("state").as_string() == "new");
    BOOST_TEST(whole.at("action").as_int64() == 78);
    BOOST_TEST(buttons() == before + 1);
    auto const none = ok("rule.cell.reset", cell("start_button", "2/1/1/20")); // both values at once
    BOOST_TEST(none.at("state").as_string() == "not there");
    BOOST_TEST(buttons() == before);
    BOOST_TEST(written() == 0);

    BOOST_TEST(set("start_button", "2/1/1/0", "*", "0", "3").at("state").as_string() == "taken out");
    BOOST_TEST(row("start_button", "2/1/1/0", "3").at("state").as_string() == "taken out");
    BOOST_TEST(row("start_button", "2/1/1/0").at("is_item").as_int64() == 0); // elsewhere it is there
    BOOST_TEST(refused("start_button", "2/1/1/0", "*", "1") == "invalid_argument");
    BOOST_TEST(refused("start_button", "2/1/1/21", "*", "0") == "not_found"); // nothing to take out
    BOOST_TEST(!ok("rule.cell.reset", cell("start_button", "2/1/1/0", "*", "3")).contains("state"));
    // Nobody could play without it.
    BOOST_TEST(refused("experience", "1/10", "*", "0") == "conflict");
    BOOST_TEST(refused("class_level", "2/1/20", "*", "0", "3") == "conflict");
    BOOST_TEST(set("start_place", "1/10/3", "*", "0").at("state").as_string() == "taken out"); // no blood elf hunter begins any more
    BOOST_TEST(written() == 1);
}

// A mod and an event stay when an administrator takes back what was changed by hand.
BOOST_FIXTURE_TEST_CASE(what_others_changed_in_a_table_stays, Tables)
{
    rules::Cell const level{.table = "experience", .row = "1/10", .column = "experience"};
    BOOST_REQUIRE(rules::change(db, level, rules::every_realm, rules::How::sets, 4000, {.who = rules::Who::mod, .name = "long way"}, 5).has_value());
    BOOST_REQUIRE(rules::change(db, level, rules::every_realm, rules::How::multiplies, 0.5, {.who = rules::Who::event, .name = "week-end"}, 5).has_value());
    BOOST_TEST(takes() == 2000);
    BOOST_TEST(set("experience", "1/10", "experience", "3000").at("experience").as_int64() == 1500);
    BOOST_TEST((row("experience", "1/10").at("by") == json::array{"mod long way", "administrator tester", "event week-end"}));
    BOOST_TEST(ok("rule.cell.reset", cell("experience", "1/10")).at("experience").as_int64() == 2000);
    BOOST_TEST(written() == 2);
}

// What a realm is told has a limit: a change more, and its map would hear of none.
BOOST_FIXTURE_TEST_CASE(a_realm_has_no_more_changes_than_can_be_told, Tables)
{
    auto const fill = [&](int realm, std::size_t count) {
        for (std::size_t done = 0; done < count;)
        {
            std::string sql;
            for (std::size_t i = 0; i < 1000 && done < count; ++i, ++done)
                sql += std::format("{} ({}, 'experience', '1/10', 'experience', 0, '5', 0, '{}', 0)", sql.empty() ? "" : ",", realm, done);
            BOOST_REQUIRE(db.execute_script("INSERT INTO rule_change (realm_id, table_name, row_key, column_name, multiplies, new_value, author_kind, author, changed_at) VALUES" + sql).has_value());
        }
    };
    constexpr std::size_t half = link::limits::rule_changes / 2;
    fill(0, half);
    fill(1, link::limits::rule_changes - half - 1);
    BOOST_TEST(set("experience", "1/11", "experience", "5", "1").at("experience").as_int64() == 5); // the last one there is room for
    BOOST_TEST(refused("experience", "1/12", "experience", "5", "1") == "conflict");
    BOOST_TEST(refused("experience", "1/12", "experience", "5") == "conflict"); // that realm would be told of it too
    BOOST_TEST(set("experience", "1/11", "experience", "6", "1").at("experience").as_int64() == 6); // in the place of another
    BOOST_TEST(set("experience", "1/12", "experience", "5", "4").at("experience").as_int64() == 5); // another realm
}

// Who only reads changes nothing: these two are answered where nothing can be written.
BOOST_FIXTURE_TEST_CASE(the_tables_are_read_where_nothing_can_be_written, Tables)
{
    for (std::string_view const name : {"rule.tables", "rule.rows", "rule.cell.set", "rule.cell.reset"})
    {
        auto const* const command = admin::find_command(api::login_commands(), name);
        BOOST_TEST_REQUIRE((command != nullptr));
        BOOST_TEST(command->writes == name.starts_with("rule.cell."), name);
        BOOST_TEST(api::is_long_read(name) == !command->writes, name);
    }
    if (db.engine() != store::Engine::sqlite)
        return;
    set("experience", "1/10", "experience", "5000");
    BOOST_REQUIRE(db.execute_script("PRAGMA query_only = ON").has_value());
    BOOST_TEST(takes("1") == 5000);
    BOOST_TEST(ok("rule.tables").at("tables").as_array().size() == rules::tables.size());
    BOOST_REQUIRE(db.execute_script("PRAGMA query_only = OFF").has_value());
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(api_settings)

BOOST_AUTO_TEST_CASE(get_set_reset_list)
{
    Api api;
    auto const list = api.ok("setting.list");
    BOOST_TEST(list.at("settings").as_array().size() == setting::all.size());
    BOOST_TEST(list.at("unknown").as_array().empty());

    auto got = api.ok("setting.get", {{"key", "login.port"}});
    BOOST_TEST(field(got, "applies") == "next_start");
    BOOST_TEST(field(got, "value") == "3724");
    BOOST_TEST(got.at("is_default").as_bool());
    got = api.ok("setting.get", {{"key", "realm_list.hide_offline"}});
    BOOST_TEST(field(got, "applies") == "now");
    BOOST_TEST(field(got, "type") == "boolean");

    auto const set = api.ok("setting.set", {{"key", "realm_list.hide_offline"}, {"value", "on"}});
    BOOST_TEST(field(set, "value") == "true");
    BOOST_TEST(!set.at("is_default").as_bool());
    BOOST_TEST(set.at("updated_at").as_int64() == start_time);
    BOOST_TEST(api.settings.boolean(setting::hide_offline_realms)); // the running server's copy
    BOOST_TEST(api.text("SELECT value FROM setting WHERE setting_key = 'realm_list.hide_offline'") == "true");
    BOOST_REQUIRE(api.changed.size() == 1u);
    BOOST_TEST(api.changed[0] == "realm_list.hide_offline");

    auto const reset = api.ok("setting.reset", {{"key", "realm_list.hide_offline"}});
    BOOST_TEST(reset.at("is_default").as_bool());
    BOOST_TEST(!api.settings.boolean(setting::hide_offline_realms));
    BOOST_TEST(api.value("SELECT count(*) FROM setting WHERE setting_key = 'realm_list.hide_offline'") == 0);
    BOOST_TEST(api.changed.size() == 2u);

    BOOST_TEST(api.error("setting.set", {{"key", "login.port"}, {"value", "70000"}}) == "invalid_argument");
    BOOST_TEST(api.error("setting.set", {{"key", "log.level"}, {"value", "loud"}}) == "invalid_argument");
    BOOST_TEST(api.error("setting.set", {{"key", "no.such"}, {"value", "1"}}) == "not_found");
    BOOST_TEST(api.error("setting.get", {{"key", "no.such"}}) == "not_found");
    BOOST_TEST(api.error("setting.reset", {{"key", "no.such"}}) == "not_found");
    BOOST_TEST(api.changed.size() == 2u); // refused changes are not applied
    BOOST_TEST(api.settings.integer(setting::login_port) == 3724);
}

BOOST_AUTO_TEST_CASE(status_of_the_server)
{
    Api api;
    auto const brief = api.ok("status", {{"brief", true}});
    BOOST_TEST(brief.at("pid").as_int64() == 42);
    BOOST_TEST(brief.at("database").at("path").as_string() == "here");
    BOOST_TEST(!brief.contains("totals")); // nothing is counted for who asks often
    auto const status = api.ok("status");
    BOOST_TEST(status.at("pid").as_int64() == 42); // the live part
    BOOST_TEST(status.at("service").as_string() == "login");
    BOOST_TEST(status.at("api_version").as_int64() == 1);
    BOOST_TEST(status.at("database").at("schema").as_int64() == store::latest_version(db::schema()));
    BOOST_TEST(status.at("database").at("latest_schema").as_int64() == store::latest_version(db::schema()));
    BOOST_TEST(status.at("totals").at("accounts").as_int64() == 9);
    BOOST_TEST(status.at("totals").at("realms").as_int64() == 4);
    BOOST_TEST(status.at("totals").at("realms_online").as_int64() == 3);
    BOOST_TEST(status.at("totals").at("account_bans").as_int64() == 2);
    BOOST_TEST(status.at("totals").at("ip_bans").as_int64() == 0);
}

BOOST_AUTO_TEST_SUITE_END()
