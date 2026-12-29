// SPDX-License-Identifier: MIT
// The messages, a service's table and its dispatcher, the generic commands (settings, status), the table
// of the services, and the socket server. the login service's own commands are tested in cm_login_api_tests.
#define BOOST_TEST_MODULE cm_admin
#include <boost/test/included/unit_test.hpp>

#include <cm/admin/ApiServer.h>
#include <cm/admin/Client.h>
#include <cm/admin/Commands.h>
#include <cm/admin/Dispatcher.h>
#include <cm/admin/Envelope.h>
#include <cm/admin/Generic.h>
#include <cm/admin/Services.h>
#include <cm/admin/Socket.h>

#include <cm/log/Log.h>
#include <cm/paths/Paths.h>
#include <cm/paths/Private.h>
#include <cm/store/Database.h>
#include <cm/store/Migrations.h>
#include <cm/store/Settings.h>
#include <cm/store/Writer.h>
#include <cm/test/TempDir.h>

#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/local/stream_protocol.hpp>
#include <boost/asio/read_until.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/asio/write.hpp>
#include <boost/json/parse.hpp>
#include <boost/json/serialize.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <mutex>
#include <chrono>
#include <filesystem>
#include <format>
#include <fstream>
#include <future>
#include <memory>
#include <string>
#include <thread>
#include <variant>
#include <vector>

using namespace cm::admin;
namespace json = boost::json;
namespace asio = boost::asio;

namespace
{

constexpr std::array<Choice, 2> colours{{{"red", 1}, {"blue", 2}}};
constexpr std::array thing_args{
    ArgSpec{.name = "name", .type = ArgType::text, .help = "a name", .required = true, .positional = true, .max_length = 8},
    ArgSpec{.name = "secret", .type = ArgType::password, .help = "a password", .max_length = 16},
    ArgSpec{.name = "count", .type = ArgType::integer, .help = "a count", .min = 0, .max = 10},
    ArgSpec{.name = "flag", .type = ArgType::boolean, .help = "a flag"},
    ArgSpec{.name = "colour", .type = ArgType::choice, .help = "a colour", .min = 1, .max = 2, .choices = colours},
    ArgSpec{.name = "for", .type = ArgType::duration, .help = "how long"}};
constexpr std::array<CommandSpec, 2> own_commands{{
    {"thing.do", "do a thing", thing_args, true},
    {"thing.list", "list the things", {}, false},
}};
constexpr auto table = with_generic_commands(own_commands);
static_assert(table.size() == own_commands.size() + generic::commands.size());
static_assert(table.front().name == "thing.do" && table.back().name == "api.ping");

constexpr std::array<std::string_view, 2> modes{"fast", "slow"};
constexpr std::array<cm::store::SettingDef, 3> setting_defs{{
    {.key = "thing.port", .type = cm::store::SettingType::integer, .default_value = "3724", .description = "a port",
        .min = 1, .max = 65535},
    {.key = "thing.flag", .type = cm::store::SettingType::boolean, .default_value = "false", .description = "a flag"},
    {.key = "thing.mode", .type = cm::store::SettingType::text, .default_value = "fast", .description = "a mode",
        .choices = modes},
}};

constexpr std::string_view setting_table = "CREATE TABLE setting (setting_key TEXT PRIMARY KEY NOT NULL, value TEXT NOT NULL, "
                                           "updated_at INTEGER NOT NULL) STRICT, WITHOUT ROWID";

cm::store::Database settings_database()
{
    auto db = cm::store::Database::open_in_memory();
    BOOST_REQUIRE(db.has_value());
    BOOST_REQUIRE(db->execute_script(setting_table).has_value());
    return std::move(*db);
}

cm::store::Settings load_settings(cm::store::Database& db)
{
    auto settings = cm::store::Settings::load(db, setting_defs);
    BOOST_REQUIRE(settings.has_value());
    return std::move(*settings);
}

// A service of its own: the test table, the generic commands, a settings table, an observer.
struct TestService
{
    cm::store::Database db = settings_database();
    cm::store::Settings settings = load_settings(db);
    Dispatcher dispatcher{"cm_thing", table};
    std::vector<std::string> changed;
    std::vector<std::string> observed;
    Caller caller{"tester"};

    TestService()
    {
        dispatcher.add("thing.do", [](Args const& args, Caller const&) -> Result { return args.values(); });
        dispatcher.add("thing.list", [](Args const&, Caller const& who) -> Result {
            return json::object{{"by", who.name}};
        });
        add_setting_commands(dispatcher,
            SettingsContext{.db = db,
                .settings = settings,
                .now = [] { return std::int64_t{1'800'000'000}; },
                .applies_live = [](std::string_view key) { return key != "thing.port"; },
                .on_changed = [this](std::string_view key) {
                    changed.emplace_back(key);
                    return key == "thing.mode" ? std::vector<std::string>{"mode changed"} : std::vector<std::string>{};
                }});
        add_status_command(dispatcher, StatusContext{.db = nullptr, .schema = {}, .service_part = [] {
            return cm::expected<json::object, ApiError>{json::object{{"pid", 42}}};
        }});
        dispatcher.set_observer([this](CommandSpec const& command, Args const& args, Caller const&, Result const&) {
            observed.push_back(std::string{command.name} + " " + json::serialize(args.values()));
        });
    }

    Result run(std::string_view name, json::object args = {})
    {
        return dispatcher.dispatch(Request{1, std::string{name}, std::move(args)}, caller);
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
};

// A directory of its own, removed with this object (short: a socket path must fit in 107 bytes unless SocketName
// helps).
struct TempDir : cm::test::TempDir
{
    TempDir() : cm::test::TempDir{"cm_admin"} {}
};

} // namespace

BOOST_AUTO_TEST_SUITE(messages)

BOOST_AUTO_TEST_CASE(requests_are_parsed_strictly)
{
    auto const good = parse_request(R"({"op":"cmd","id":7,"name":"status","args":{"a":1}})");
    BOOST_REQUIRE(good.has_value());
    BOOST_TEST(good->id.as_int64() == 7);
    BOOST_TEST(good->name == "status");
    BOOST_TEST(good->args.size() == 1u);

    auto const no_args = parse_request(R"({"name":"status","id":"abc","op":"cmd"})");
    BOOST_REQUIRE(no_args.has_value());
    BOOST_TEST(no_args->id.as_string() == "abc");
    BOOST_TEST(no_args->args.empty());

    struct Case
    {
        char const* line;
        char const* code;
        bool id_echoed;
    };
    std::string const deep = std::string(20, '[') + std::string(20, ']');
    std::string const deep_line = R"({"op":"cmd","id":1,"name":"x","args":{"a":)" + deep + "}}";
    std::string const long_id = R"({"op":"cmd","id":")" + std::string(65, 'x') + R"(","name":"status"})";
    std::vector<Case> const cases{
        {"", "bad_request", false},
        {"not json", "bad_request", false},
        {"[1,2]", "bad_request", false},
        {R"({"op":"cmd","name":"status"})", "bad_request", false},
        {R"({"op":"cmd","id":1.5,"name":"status"})", "bad_request", false},
        {R"({"op":"cmd","id":-1,"name":"status","extra":true})", "bad_request", true},
        {R"({"op":"snapshot","id":2,"name":"status"})", "bad_request", true}, // sub and unsub: a subscription
        {R"({"id":3,"name":"status"})", "bad_request", true},
        {R"({"op":"cmd","id":4})", "bad_request", true},
        {R"({"op":"cmd","id":5,"name":""})", "bad_request", true},
        {R"({"op":"cmd","id":6,"name":"status","args":[]})", "bad_request", true},
        {R"({"op":1,"id":8,"name":"status"})", "bad_request", true},
        {"{\"op\":\"cmd\",\"id\":9,\"name\":\"st\xff\"}", "bad_request", false},
        {deep_line.c_str(), "bad_request", false},
        {long_id.c_str(), "bad_request", false},
    };
    for (auto const& c : cases)
    {
        BOOST_TEST_CONTEXT(c.line)
        {
            auto const parsed = parse_request(c.line);
            BOOST_REQUIRE(!parsed.has_value());
            BOOST_TEST(parsed.error().error.code == c.code);
            BOOST_TEST(!parsed.error().error.message.empty());
            BOOST_TEST(parsed.error().id.is_null() == !c.id_echoed);
        }
    }
    auto const huge = parse_request(std::string(max_request_size + 1, ' '));
    BOOST_REQUIRE(!huge.has_value());
    BOOST_TEST(huge.error().error.code == "too_large");
}

BOOST_AUTO_TEST_CASE(replies_and_requests_round_trip)
{
    auto const line = encode_reply(json::value("x1"), json::value(json::object{{"n", 3}}));
    BOOST_TEST(line.back() == '\n');
    BOOST_TEST(line.find('\n') == line.size() - 1);
    auto const reply = parse_reply(std::string_view{line}.substr(0, line.size() - 1));
    BOOST_REQUIRE(reply.has_value());
    BOOST_TEST(reply->id.as_string() == "x1");
    BOOST_REQUIRE(reply->result.has_value());
    BOOST_TEST(reply->result->as_object().at("n").as_int64() == 3);

    auto const failed =
        encode_reply(5, cm::unexpected(make_error(code::not_found, "no \"such\"\naccount")));
    BOOST_TEST(failed.find('\n') == failed.size() - 1); // one line, whatever the message holds
    auto const parsed = parse_reply(std::string_view{failed}.substr(0, failed.size() - 1));
    BOOST_REQUIRE(parsed.has_value());
    BOOST_REQUIRE(!parsed->result.has_value());
    BOOST_TEST(parsed->result.error().code == "not_found");
    BOOST_TEST(parsed->result.error().message == "no \"such\"\naccount");
    BOOST_TEST(json::parse(failed).as_object().at("ok").as_bool() == false);

    Request request{json::value(9), "account.show", json::object{{"name", "bob"}}};
    auto const encoded = encode_request(request);
    auto const back = parse_request(std::string_view{encoded}.substr(0, encoded.size() - 1));
    BOOST_REQUIRE(back.has_value());
    BOOST_TEST(back->name == "account.show");
    BOOST_TEST(back->args.at("name").as_string() == "bob");
    BOOST_TEST(!parse_reply(R"({"op":"cmd","id":1,"ok":true})").has_value());
    BOOST_TEST(!parse_reply("garbage").has_value());
}

BOOST_AUTO_TEST_CASE(durations)
{
    auto const seconds = [](std::string_view text) { return parse_duration(text).value_or(Duration{-1}).seconds; };
    BOOST_TEST(seconds("90").value() == 90);
    BOOST_TEST(seconds("90s").value() == 90);
    BOOST_TEST(seconds("15m").value() == 900);
    BOOST_TEST(seconds("12h").value() == 43200);
    BOOST_TEST(seconds("7d").value() == 604800);
    BOOST_TEST(seconds("1w2d3h4m5s").value() == 7 * 86400 + 2 * 86400 + 3 * 3600 + 4 * 60 + 5);
    BOOST_TEST(parse_duration("permanent").has_value());
    BOOST_TEST(!parse_duration("permanent")->seconds.has_value());
    for (std::string_view const bad : {"", "0", "0s", "-5", "1h30", "h", "5y", "1.5h", "permanently", "99999999999w",
             "9223372036854775807", " 5m"})
    {
        BOOST_TEST_CONTEXT(bad)
        {
            BOOST_TEST(!parse_duration(bad).has_value());
        }
    }
    BOOST_TEST(format_duration(42) == "42s");
    BOOST_TEST(format_duration(3 * 3600 + 120) == "3h 2m");
    BOOST_TEST(format_duration(2 * 86400 + 60) == "2d 0h 1m");
}


BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(dispatcher)

BOOST_AUTO_TEST_CASE(lines_in_lines_out)
{
    TestService service;
    auto const reply =
        json::parse(service.dispatcher.handle_line(R"({"op":"cmd","id":"a","name":"api.ping"})", service.caller));
    BOOST_TEST(reply.at("op").as_string() == "reply");
    BOOST_TEST(reply.at("id").as_string() == "a");
    BOOST_TEST(reply.at("ok").as_bool());
    BOOST_TEST(reply.at("data").at("pong").as_bool());
    BOOST_TEST(reply.at("data").at("service").as_string() == "cm_thing");

    auto const bad = json::parse(service.dispatcher.handle_line("{nope", service.caller));
    BOOST_TEST(bad.at("id").is_null());
    BOOST_TEST(bad.at("error").at("code").as_string() == "bad_request");

    auto const unknown =
        json::parse(service.dispatcher.handle_line(R"({"op":"cmd","id":2,"name":"no.such"})", service.caller));
    BOOST_TEST(unknown.at("id").as_int64() == 2);
    BOOST_TEST(unknown.at("error").at("code").as_string() == "unknown_command");

    BOOST_TEST(service.ok("thing.list").at("by").as_string() == "tester");
}

BOOST_AUTO_TEST_CASE(the_table_is_the_service_own_and_every_command_has_a_handler)
{
    TestService service;
    BOOST_TEST(service.dispatcher.service() == "cm_thing");
    BOOST_TEST(service.dispatcher.commands().size() == table.size());
    for (auto const& command : table)
    {
        BOOST_TEST_CONTEXT(command.name)
        {
            BOOST_TEST(service.dispatcher.handles(command.name));
            BOOST_TEST(!command.summary.empty());
        }
    }
    auto const described = service.ok("api.commands");
    BOOST_TEST(described.at("service").as_string() == "cm_thing");
    BOOST_TEST(described.at("version").as_int64() == 1);
    BOOST_TEST(described.at("commands").as_array().size() == table.size());
    auto const& first = described.at("commands").as_array().front().as_object();
    BOOST_TEST(first.at("name").as_string() == "thing.do");
    BOOST_TEST(first.at("writes").as_bool());
    BOOST_TEST(first.at("args").as_array().size() == thing_args.size());

    // A handler for a name outside the table is never called; a command of the table without one is unknown.
    Dispatcher bare{"cm_bare", table};
    bare.add("other.thing", [](Args const&, Caller const&) -> Result { return json::object{}; });
    BOOST_TEST(!bare.handles("other.thing"));
    BOOST_TEST(!bare.handles("thing.do"));
    BOOST_TEST(bare.handles("api.ping"));
    auto const refused = bare.dispatch(Request{1, "other.thing", {}}, Caller{"x"});
    BOOST_REQUIRE(!refused.has_value());
    BOOST_TEST(refused.error().code == "unknown_command");
    BOOST_TEST(!bare.dispatch(Request{1, "thing.do", {{"name", "a"}}}, Caller{"x"}).has_value());

    BOOST_TEST(find_command(table, "setting.set") != nullptr);
    BOOST_TEST(find_command(table, "account.create") == nullptr);
    BOOST_TEST(find_arg(*find_command(table, "thing.do"), "colour") != nullptr);
    BOOST_TEST(domain_of("realm.setting.set") == "realm");
    BOOST_TEST(domain_of("status") == "status");
}

BOOST_AUTO_TEST_CASE(arguments_are_checked_and_normalised)
{
    TestService service;
    std::vector<json::object> const refused{
        {},                                          // name missing
        {{"name", 3}},                               // not a text
        {{"name", "ABCDEFGHI"}},                     // 9 bytes
        {{"name", "a\tb"}},                          // control character
        {{"name", "a"}, {"count", 11}},              // out of range
        {{"name", "a"}, {"count", "3"}},             // a text, not an integer
        {{"name", "a"}, {"count", 1.0}},             // a real, not an integer
        {{"name", "a"}, {"flag", 1}},                // not a boolean
        {{"name", "a"}, {"colour", "green"}},        // not a choice
        {{"name", "a"}, {"colour", 3}},              // number out of range
        {{"name", "a"}, {"for", "soon"}},            // not a duration
        {{"name", "a"}, {"for", 0}},                 // zero
        {{"name", "a"}, {"for", -60}},               // negative
        {{"name", "a"}, {"secret", std::string(17, 'p')}}, // password too long
        {{"name", "a"}, {"no_such", 1}},             // unknown
    };
    for (auto const& args : refused)
    {
        BOOST_TEST_CONTEXT(json::serialize(args))
        {
            BOOST_TEST(service.error("thing.do", args) == "invalid_argument");
        }
    }
    // Choices by name (any case) or number, durations as text or seconds.
    auto const done = service.ok("thing.do", {{"name", "a"}, {"colour", "BLUE"}, {"for", "1h"}, {"flag", true}});
    BOOST_TEST(done.at("colour").as_int64() == 2);
    BOOST_TEST(done.at("for").as_int64() == 3600);
    BOOST_TEST(service.ok("thing.do", {{"name", "a"}, {"colour", 1}}).at("colour").as_int64() == 1);
    auto const permanent = check_args(*find_command(table, "thing.do"), json::object{{"name", "x"}, {"for", "permanent"}});
    BOOST_REQUIRE(permanent.has_value());
    BOOST_TEST(permanent->has("for"));
    BOOST_TEST(!permanent->duration("for").seconds.has_value());
    BOOST_TEST(permanent->required_text("name") == "x");
    BOOST_TEST(permanent->required_integer("count") == 0); // not given
    BOOST_TEST(!permanent->boolean("flag").has_value());
}

BOOST_AUTO_TEST_CASE(passwords_never_reach_the_observer)
{
    TestService service;
    service.ok("thing.do", {{"name", "carol"}, {"secret", "hunter2"}});
    BOOST_REQUIRE(service.observed.size() == 1u);
    BOOST_TEST(service.observed[0].find("hunter") == std::string::npos, service.observed[0]);
    BOOST_TEST(service.observed[0].find("carol") != std::string::npos, service.observed[0]);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(generic_commands)

BOOST_AUTO_TEST_CASE(settings_get_set_reset_list)
{
    TestService service;
    auto const list = service.ok("setting.list");
    BOOST_TEST(list.at("settings").as_array().size() == setting_defs.size());
    BOOST_TEST(list.at("unknown").as_array().empty());

    auto got = service.ok("setting.get", {{"key", "thing.port"}});
    BOOST_TEST(got.at("applies").as_string() == "next_start");
    BOOST_TEST(got.at("value").as_string() == "3724");
    BOOST_TEST(got.at("min").as_int64() == 1);
    BOOST_TEST(got.at("is_default").as_bool());
    BOOST_TEST(got.at("updated_at").is_null());
    got = service.ok("setting.get", {{"key", "thing.mode"}});
    BOOST_TEST(got.at("applies").as_string() == "now");
    BOOST_TEST(got.at("choices").as_array().size() == 2u);

    auto const set = service.ok("setting.set", {{"key", "thing.flag"}, {"value", "on"}});
    BOOST_TEST(set.at("value").as_string() == "true");
    BOOST_TEST(!set.at("is_default").as_bool());
    BOOST_TEST(set.at("updated_at").as_int64() == 1'800'000'000);
    BOOST_TEST(!set.contains("warnings"));
    BOOST_TEST(service.settings.boolean(setting_defs[1])); // the running service's copy
    auto const mode = service.ok("setting.set", {{"key", "thing.mode"}, {"value", "slow"}});
    BOOST_TEST(mode.at("warnings").as_array().at(0).as_string() == "mode changed");
    BOOST_REQUIRE(service.changed.size() == 2u);
    BOOST_TEST(service.changed[0] == "thing.flag");

    auto const reset = service.ok("setting.reset", {{"key", "thing.flag"}});
    BOOST_TEST(reset.at("is_default").as_bool());
    BOOST_TEST(!service.settings.boolean(setting_defs[1]));
    BOOST_TEST(service.changed.size() == 3u);

    BOOST_TEST(service.error("setting.set", {{"key", "thing.port"}, {"value", "70000"}}) == "invalid_argument");
    BOOST_TEST(service.error("setting.set", {{"key", "thing.mode"}, {"value", "loud"}}) == "invalid_argument");
    BOOST_TEST(service.error("setting.set", {{"key", "no.such"}, {"value", "1"}}) == "not_found");
    BOOST_TEST(service.error("setting.set", {{"key", "thing.port"}}) == "invalid_argument"); // value missing
    BOOST_TEST(service.error("setting.get", {{"key", "no.such"}}) == "not_found");
    BOOST_TEST(service.error("setting.reset", {{"key", "no.such"}}) == "not_found");
    BOOST_TEST(service.changed.size() == 3u); // refused changes are not applied
}

// A service with a writer thread: setting.set and setting.reset write through it (the writer never meets a second
// writing connection, so it stays healthy), and the running settings change once the write is durable. A writer that
// cannot write: `unavailable`, and nothing changes, neither now nor when the writer comes back.
BOOST_AUTO_TEST_CASE(settings_written_through_the_service_writer)
{
    TempDir dir;
    auto const file = dir.path() / "thing.db";
    {
        auto created = cm::store::Database::open(file);
        BOOST_REQUIRE(created.has_value());
        BOOST_REQUIRE(created->execute_script(setting_table).has_value());
    }
    auto writer = cm::store::Writer::open(file, {.retry_interval = std::chrono::milliseconds{50}});
    BOOST_REQUIRE(writer.has_value());
    auto reader = cm::store::Database::open(file, {.create = false, .read_only = true});
    BOOST_REQUIRE(reader.has_value());
    auto settings = load_settings(*reader);
    std::mutex lock;
    std::vector<std::string> changed;
    std::chrono::milliseconds patience = std::chrono::seconds{30}; // a busy disk takes its time
    Dispatcher dispatcher{"cm_thing", table};
    add_setting_commands(dispatcher,
        SettingsContext{.db = *reader, // never written: the writes go through the writer
            .settings = settings,
            .now = [] { return std::int64_t{1'800'000'000}; },
            .applies_live = {},
            .on_changed = [&](std::string_view key) {
                BOOST_TEST(!lock.try_lock()); // called with the lock held
                changed.emplace_back(key);
                return std::vector<std::string>{};
            },
            .write = [&](SettingWrite write) { return through_writer(**writer, patience)(std::move(write)); },
            .lock = &lock});
    Caller const caller{"tester"};
    auto const run = [&](std::string_view name, json::object args) {
        return dispatcher.dispatch(Request{1, std::string{name}, std::move(args)}, caller);
    };
    // The row of `key` in the table: its value, or "(none)".
    auto const stored = [&](std::string const& key) -> std::string {
        auto statement = reader->query("SELECT value FROM setting WHERE setting_key = ?1", key);
        BOOST_REQUIRE(statement.has_value());
        auto const row = statement->next();
        BOOST_REQUIRE(row.has_value());
        return *row ? statement->text(0) : std::string{"(none)"};
    };

    auto set = run("setting.set", {{"key", "thing.port"}, {"value", "4000"}});
    BOOST_REQUIRE(set.has_value());
    BOOST_TEST(set->as_object().at("value").as_string() == "4000");
    BOOST_TEST(settings.integer(setting_defs[0]) == 4000);
    BOOST_TEST(stored("thing.port") == "4000"); // durable before the answer
    BOOST_TEST(run("setting.reset", {{"key", "thing.port"}}).has_value());
    BOOST_TEST(settings.integer(setting_defs[0]) == 3724);
    BOOST_TEST(stored("thing.port") == "(none)");
    BOOST_TEST(!run("setting.set", {{"key", "thing.port"}, {"value", "0"}}).has_value()); // checked before writing
    BOOST_TEST((((*writer)->state().health == cm::store::WriterHealth::healthy)));
    BOOST_TEST(changed.size() == 2U);

    // Another program holds the write lock: the writer turns degraded; the command answers `unavailable` (after its
    // wait), then at once while the writer is degraded. Nothing changes, even once the lock is released.
    auto tool = cm::store::Database::open(file, {.create = false});
    BOOST_REQUIRE(tool.has_value());
    auto held = tool->begin();
    BOOST_REQUIRE(held.has_value());
    patience = std::chrono::milliseconds{300}; // no answer will come
    auto refused = run("setting.set", {{"key", "thing.mode"}, {"value", "slow"}});
    BOOST_REQUIRE(!refused.has_value());
    BOOST_TEST(refused.error().code == "unavailable");
    BOOST_TEST((((*writer)->state().reason == cm::store::DegradedReason::locked)));
    refused = run("setting.set", {{"key", "thing.flag"}, {"value", "true"}});
    BOOST_REQUIRE(!refused.has_value());
    BOOST_TEST(refused.error().code == "unavailable");
    held->rollback();
    for (int i = 0; i < 200 && (*writer)->state().health != cm::store::WriterHealth::healthy; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds{10});
    BOOST_REQUIRE((((*writer)->state().health == cm::store::WriterHealth::healthy)));
    (*writer)->stop();
    BOOST_TEST(settings.text(setting_defs[2]) == "fast");
    BOOST_TEST(!settings.boolean(setting_defs[1]));
    BOOST_TEST(stored("thing.mode") == "(none)"); // the late run of the abandoned write wrote nothing
    BOOST_TEST(changed.size() == 2U);
}

// Answered later: the thread of the service never waits, two changes at once keep each other's, a failed one changes nothing.
BOOST_AUTO_TEST_CASE(settings_written_later)
{
    auto db = cm::store::Database::open_in_memory();
    BOOST_REQUIRE(db.has_value());
    BOOST_REQUIRE(db->execute_script(setting_table).has_value());
    auto settings = load_settings(*db);
    std::vector<std::pair<SettingWrite, std::function<void(cm::expected<void, cm::store::Error>)>>> given;
    std::vector<std::string> changed;
    Dispatcher dispatcher{"cm_thing", table};
    add_setting_commands(dispatcher,
        SettingsContext{.db = *db,
            .settings = settings,
            .now = [] { return std::int64_t{1'800'000'000}; },
            .applies_live = {},
            .on_changed = [&](std::string_view key) {
                changed.emplace_back(key);
                return std::vector<std::string>{};
            },
            .write_later = [&](SettingWrite write, auto done) { given.emplace_back(std::move(write), std::move(done)); }});
    std::vector<cm::admin::Result> answers;
    auto const ask = [&](std::string_view name, json::object args) {
        dispatcher.dispatch_async(Request{1, std::string{name}, std::move(args)}, Caller{"tester"}, [&](cm::admin::Result result) { answers.push_back(std::move(result)); });
    };
    ask("setting.set", {{"key", "thing.port"}, {"value", "4000"}});
    ask("setting.set", {{"key", "thing.mode"}, {"value", "slow"}});
    ask("setting.set", {{"key", "thing.flag"}, {"value", "true"}});
    ask("setting.set", {{"key", "thing.port"}, {"value", "0"}}); // refused at once
    BOOST_REQUIRE(answers.size() == 1U);
    BOOST_TEST(!answers.front().has_value());
    BOOST_REQUIRE(given.size() == 1U); // one at a time
    BOOST_TEST(settings.integer(setting_defs[0]) == 3724); // not before it is durable

    auto const run = [&](std::size_t at, bool fails = false) {
        auto const [write, done] = given.at(at);
        auto const status = write(*db);
        BOOST_TEST(status.has_value());
        BOOST_TEST(write(*db).has_value()); // a writer may run it twice
        done(fails ? cm::expected<void, cm::store::Error>{cm::unexpected(cm::store::Error{cm::store::ErrorKind::busy, 0, "no disk"})} : status);
    };
    run(0);
    BOOST_TEST(settings.integer(setting_defs[0]) == 4000);
    BOOST_REQUIRE(given.size() == 2U);
    run(1, true);
    BOOST_TEST(settings.text(setting_defs[2]) == "fast");
    BOOST_REQUIRE(given.size() == 3U); // the others go on
    run(2);
    BOOST_TEST(settings.boolean(setting_defs[1]));
    BOOST_TEST(settings.integer(setting_defs[0]) == 4000);
    BOOST_REQUIRE(answers.size() == 4U);
    BOOST_TEST(answers[1].has_value());
    BOOST_TEST(answers[2].error().code == "unavailable");
    BOOST_TEST(answers[3].has_value());
    BOOST_TEST((changed == std::vector<std::string>{"thing.port", "thing.flag"}));
}

BOOST_AUTO_TEST_CASE(status_has_the_service_part_and_the_database)
{
    TestService service;
    auto const status = service.ok("status");
    BOOST_TEST(status.at("pid").as_int64() == 42);
    auto const server = database_place(cm::store::ServerOptions{.user = "cm", .password = "s3cret", .database = "game"});
    BOOST_TEST(server.at("engine").as_string() == "MySQL");
    BOOST_TEST(!json::serialize(server).contains("s3cret"));
    BOOST_TEST(status.at("service").as_string() == "cm_thing");
    BOOST_TEST(status.at("api_version").as_int64() == 1);
    BOOST_TEST(!status.contains("database"));

    // With a database: its schema against the program's.
    TempDir dir;
    auto db = cm::store::Database::open(dir.path() / "thing.db");
    BOOST_REQUIRE(db.has_value());
    cm::store::Schema const schema{0x54455354,
        {{1, "one", {cm::store::create_table({.name = "t", .columns = {cm::store::integer("x").primary_key()}, .key = {}, .checks = {}})}}}};
    BOOST_REQUIRE(cm::store::migrate(*db, schema, {"test", 1, false}).has_value());
    Dispatcher dispatcher{"cm_thing", table};
    add_status_command(dispatcher, StatusContext{.db = &*db, .schema = schema, .service_part = {}});
    auto const with_db = dispatcher.dispatch(Request{1, "status", {}}, Caller{"x"});
    BOOST_REQUIRE(with_db.has_value());
    auto const& database = with_db->at("database").as_object();
    BOOST_TEST(database.at("engine").as_string() == "SQLite");
    BOOST_TEST(database.at("schema").as_int64() == 1);
    BOOST_TEST(database.at("latest_schema").as_int64() == 1);
    BOOST_TEST(database.at("path").as_string() == cm::paths::to_utf8(dir.path() / "thing.db"));
    BOOST_TEST(database.at("size").as_int64() > 0);

    // A failing part fails the command.
    Dispatcher failing{"cm_thing", table};
    add_status_command(failing, StatusContext{.db = nullptr, .schema = {}, .service_part = [] {
        return cm::expected<json::object, ApiError>{cm::unexpected(make_error(code::unavailable, "busy"))};
    }});
    auto const refused = failing.dispatch(Request{1, "status", {}}, Caller{"x"});
    BOOST_REQUIRE(!refused.has_value());
    BOOST_TEST(refused.error().code == "unavailable");
}

BOOST_AUTO_TEST_CASE(database_errors_as_the_api_says_them)
{
    BOOST_TEST(from_store(cm::store::Error{cm::store::ErrorKind::busy, 5, "locked"}).code == "unavailable");
    BOOST_TEST(from_store(cm::store::Error{cm::store::ErrorKind::constraint, 19, "UNIQUE"}).code == "conflict");
    BOOST_TEST(from_store(cm::store::Error{cm::store::ErrorKind::sql, 1, "syntax"}).code == "internal");
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(services)

BOOST_AUTO_TEST_CASE(each_service_has_a_name_and_a_socket)
{
    BOOST_TEST(to_string(cm::admin::Service::login) == "login");
    BOOST_TEST(to_string(cm::admin::Service::supervisor) == "supervisor");
    BOOST_TEST(socket_path("/srv/centre", cm::admin::Service::store) == std::filesystem::path{"/srv/centre"} / "store.sock");
    for (auto const service : all_services)
    {
        BOOST_TEST((parse_service(to_string(service)) == service));
        BOOST_TEST(socket_path("d", service).filename() == std::string{to_string(service)} + ".sock");
    }
    BOOST_TEST(!parse_service("chat").has_value());
    BOOST_TEST(!parse_service("").has_value());
}

BOOST_AUTO_TEST_CASE(each_domain_has_its_service)
{
    struct Case
    {
        std::string_view command;
        cm::admin::Service service;
    };
    for (auto const& c : std::array<Case, 12>{{
             {"account.create", cm::admin::Service::login},
             {"ban.ip", cm::admin::Service::login},
             {"realm.setting.set", cm::admin::Service::login},
             {"node.invite", cm::admin::Service::login},
             {"process.list", cm::admin::Service::login},
             {"placement.list", cm::admin::Service::login},
             {"session.list", cm::admin::Service::login},
             {"char.show", cm::admin::Service::store},
             {"store.status", cm::admin::Service::store},
             {"channel.list", cm::admin::Service::social},
             {"web.account.list", cm::admin::Service::web},
             {"service.restart", cm::admin::Service::supervisor},
         }})
    {
        BOOST_TEST_CONTEXT(c.command)
        {
            auto const* domain = domain_of_command(c.command);
            BOOST_REQUIRE(domain != nullptr);
            BOOST_TEST((domain->reach == Reach::one));
            BOOST_TEST((domain->service == c.service));
            for (auto const service : all_services)
                BOOST_TEST(answers(service, *domain) == (service == c.service));
        }
    }
    BOOST_TEST((domain_of_command("status")->reach == Reach::every));
    BOOST_TEST((domain_of_command("setting.set")->reach == Reach::named));
    BOOST_TEST((domain_of_command("api.ping")->reach == Reach::named));
    BOOST_TEST(answers(cm::admin::Service::store, *find_domain("status")));
    BOOST_TEST(domain_of_command("nothing.here") == nullptr);
    // Every generic command is answered by every service; every domain is named once.
    for (auto const& command : generic::commands)
        BOOST_TEST((domain_of_command(command.name)->reach != Reach::one), command.name);
    for (auto const& domain : domains)
    {
        BOOST_TEST(find_domain(domain.name) == &domain);
        BOOST_TEST(!domain.summary.empty());
    }
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(socket_server)

namespace
{

void connect(asio::local::stream_protocol::socket& socket, std::filesystem::path const& path)
{
    SocketName const name{path};
    BOOST_REQUIRE(name.ok());
    socket.connect(asio::local::stream_protocol::endpoint{name.name()});
}

// One request on the socket, its reply line.
std::string ask(std::filesystem::path const& path, std::string_view line)
{
    asio::io_context io;
    asio::local::stream_protocol::socket socket{io};
    connect(socket, path);
    asio::write(socket, asio::buffer(std::string{line} + "\n"));
    std::string reply;
    asio::read_until(socket, asio::dynamic_buffer(reply), '\n');
    return reply.substr(0, reply.find('\n'));
}

// A service's socket server on its own thread.
struct Running
{
    explicit Running(std::filesystem::path socket) : path(std::move(socket))
    {
        log.add_function({.level = cm::log::Level::debug, .call = [this](cm::log::Level, std::string_view line) {
            std::lock_guard const lock{lines_mutex};
            lines += line;
        }});
        auto const listening = server.listen(path);
        BOOST_REQUIRE_MESSAGE(listening.has_value(), listening.error());
        thread = std::thread{[this] { io.run(); }};
    }
    Running(Running const&) = delete;
    Running& operator=(Running const&) = delete;
    ~Running()
    {
        asio::post(io, [this] { server.stop(); });
        thread.join();
    }

    [[nodiscard]] bool said(std::string_view text)
    {
        BOOST_TEST(log.flush());
        std::lock_guard const lock{lines_mutex};
        return lines.contains(text);
    }

    std::filesystem::path path;
    TestService service;
    std::mutex lines_mutex;
    std::string lines;
    cm::log::Log log; // after what it writes to
    asio::io_context io;
    ApiServer server{io, service.dispatcher, log};
    std::thread thread;
};

} // namespace

BOOST_AUTO_TEST_CASE(requests_and_replies_over_the_socket)
{
    TempDir dir;
    auto const path = socket_path(dir.path(), cm::admin::Service::login);
    BOOST_TEST((probe_socket(path) == SocketState::absent));
    {
        Running running{path};
        BOOST_TEST(!cm::paths::open_to_others(path));
        BOOST_TEST((probe_socket(path) == SocketState::answers));

        auto const reply = json::parse(ask(path, R"({"op":"cmd","id":3,"name":"thing.list"})"));
        BOOST_TEST(reply.at("id").as_int64() == 3);
        BOOST_TEST(reply.at("data").at("by").as_string().size() > 0u); // the local user's name

        // A second instance on the same directory is refused, naming the service.
        TestService other;
        cm::log::Log quiet;
        asio::io_context io;
        ApiServer second{io, other.dispatcher, quiet};
        auto const refused = second.listen(path);
        BOOST_REQUIRE(!refused.has_value());
        BOOST_TEST(refused.error().find("cm_thing already runs") != std::string::npos, refused.error());
    }
    BOOST_TEST(!std::filesystem::exists(path)); // removed at stop

    // A file nobody listens on (a server that died) is replaced.
    {
        asio::io_context io;
        SocketName const name{path};
        asio::local::stream_protocol::acceptor dead{
            io, asio::local::stream_protocol::endpoint{name.name()}, false}; // Windows has no SO_REUSEADDR for these
    }
    BOOST_TEST((probe_socket(path) == SocketState::stale));
    Running again{path};
    BOOST_TEST(again.said("left by a server that stopped"));
    BOOST_TEST(json::parse(ask(path, R"({"op":"cmd","id":1,"name":"api.ping"})")).at("ok").as_bool());

    // A file that is not a socket is never removed.
    auto const plain = dir.path() / "plain.sock";
    std::ofstream{plain} << "x";
    BOOST_TEST((probe_socket(plain) == SocketState::not_socket));
}

// A command answered later (the supervisor's log level orders wait for its services): its reply comes when it is done, and
// the requests after it on the same connection are answered after it, in order.
BOOST_AUTO_TEST_CASE(a_command_answered_later_keeps_the_order)
{
    TempDir dir;
    auto const path = socket_path(dir.path(), cm::admin::Service::login);
    Running running{path};
    asio::steady_timer later{running.io};
    running.service.dispatcher.add_async("thing.do",
        [&later](Args const& args, Caller const&, Dispatcher::Done done) {
            later.expires_after(std::chrono::milliseconds{100});
            later.async_wait([values = args.values(), done](boost::system::error_code const&) {
                done(json::object{{"later", values}});
            });
        });
    // dispatch() alone cannot wait for it: refused before anything is done.
    Dispatcher alone{"cm_thing", table};
    bool ran = false;
    alone.add_async("thing.do", [&ran](Args const&, Caller const&, Dispatcher::Done) { ran = true; });
    auto const direct = alone.dispatch(Request{1, "thing.do", json::object{{"name", "x"}}}, Caller{"tester"});
    BOOST_REQUIRE(!direct.has_value());
    BOOST_TEST(direct.error().code == code::unavailable);
    BOOST_TEST(!ran);

    asio::io_context io;
    asio::local::stream_protocol::socket socket{io};
    connect(socket, path);
    asio::write(socket, asio::buffer(std::string{R"({"op":"cmd","id":1,"name":"thing.do","args":{"name":"x"}})"} + "\n" +
                                     R"({"op":"cmd","id":2,"name":"api.ping"})" + "\n"));
    std::string replies;
    asio::read_until(socket, asio::dynamic_buffer(replies), '\n');
    auto const first = json::parse(replies.substr(0, replies.find('\n')));
    replies.erase(0, replies.find('\n') + 1);
    BOOST_TEST(first.at("id").as_int64() == 1);
    BOOST_TEST(first.at("data").at("later").at("name").as_string() == "x");
    if (replies.find('\n') == std::string::npos)
        asio::read_until(socket, asio::dynamic_buffer(replies), '\n');
    auto const second = json::parse(replies.substr(0, replies.find('\n')));
    BOOST_TEST(second.at("id").as_int64() == 2);
    BOOST_TEST(second.at("ok").as_bool());
    // The observer saw it once it was done.
    BOOST_TEST(std::ranges::count_if(running.service.observed, [](auto const& line) {
        return line.starts_with("thing.do");
    }) == 1);
}

// A subscription (op sub): answered once, then its events on the same connection, between the replies of
// other requests; it ends with unsub or when the client leaves (its cancel runs, nothing more is sent); a client that
// does not read loses events (emit says so), never holding the server.
constexpr std::array<CommandSpec, 1> watch_commands{{{"thing.watch", "watch the things", {}, false}}};
constexpr auto watch_table = with_generic_commands(watch_commands);

BOOST_AUTO_TEST_CASE(a_subscription_sends_its_events_until_it_ends)
{
    // The envelope: sub and unsub are requests; an event is a line of its own.
    auto const sub = parse_request(R"({"op":"sub","id":5,"name":"thing.watch","args":{}})");
    BOOST_REQUIRE(sub.has_value());
    BOOST_TEST((sub->op == Op::sub));
    auto const unsub = parse_request(R"({"op":"unsub","id":6,"sub":5})");
    BOOST_REQUIRE(unsub.has_value());
    BOOST_TEST((unsub->op == Op::unsub));
    BOOST_TEST(unsub->sub.as_int64() == 5);
    BOOST_TEST(!parse_request(R"({"op":"unsub","id":6})").has_value());
    BOOST_TEST(!parse_request(R"({"op":"unsub","id":6,"sub":5,"name":"x"})").has_value());
    BOOST_TEST(!parse_request(R"({"op":"cmd","id":6,"sub":5,"name":"api.ping"})").has_value());
    BOOST_TEST(!parse_request(R"({"op":"snapshot","id":6,"name":"api.ping"})").has_value());
    BOOST_TEST(encode_request(*unsub) == "{\"op\":\"unsub\",\"id\":6,\"sub\":5}\n");
    auto const event = parse_message(R"({"op":"event","sub":5,"name":"thing","data":{"n":1}})");
    BOOST_REQUIRE(event.has_value());
    BOOST_REQUIRE(std::holds_alternative<Event>(*event));
    BOOST_TEST(std::get<Event>(*event).name == "thing");
    BOOST_TEST(encode_event(5, "thing", json::object{{"n", 1}}) == "{\"op\":\"event\",\"sub\":5,\"name\":\"thing\",\"data\":{\"n\":1}}\n");

    TempDir dir;
    auto const path = socket_path(dir.path(), cm::admin::Service::login);
    asio::io_context server_io;
    Dispatcher dispatcher{"cm_thing", watch_table};
    std::atomic<int> cancelled{0};
    std::vector<Dispatcher::Emit> emits; // the server thread's
    dispatcher.add_subscription("thing.watch",
        [&](Args const&, Caller const&, Dispatcher::Emit emit, Dispatcher::Subscribed subscribed) {
            emits.push_back(emit);
            subscribed(json::object{{"watching", true}}, [&cancelled] { ++cancelled; });
            emit("thing", json::object{{"n", 1}});
        });
    // Through dispatch: refused, it lives on a connection.
    BOOST_TEST(dispatcher.dispatch(Request{1, "thing.watch", {}}, Caller{"tester"}).error().code ==
               code::invalid_argument);
    cm::log::Log quiet;
    ApiServer server{server_io, dispatcher, quiet};
    BOOST_REQUIRE(server.listen(path).has_value());
    auto guard = asio::make_work_guard(server_io);
    struct Joined // also when a check fails
    {
        asio::io_context& io;
        std::thread thread;
        ~Joined()
        {
            if (!thread.joinable())
                return;
            io.stop();
            thread.join();
        }
    } running{server_io, std::thread{[&] { server_io.run(); }}};
    auto const on_server = [&](auto f) {
        std::promise<decltype(f())> done;
        asio::post(server_io, [&] { done.set_value(f()); });
        return done.get_future().get();
    };

    asio::io_context io;
    asio::local::stream_protocol::socket socket{io};
    connect(socket, path);
    std::string input;
    auto const next = [&] {
        if (input.find('\n') == std::string::npos)
            asio::read_until(socket, asio::dynamic_buffer(input), '\n');
        auto line = input.substr(0, input.find('\n'));
        input.erase(0, input.find('\n') + 1);
        return json::parse(line).as_object();
    };
    auto const say = [&](std::string const& line) { asio::write(socket, asio::buffer(line + "\n")); };

    say(R"({"op":"sub","id":5,"name":"thing.watch"})");
    auto const reply = next();
    BOOST_TEST(reply.at("op").as_string() == "reply");
    BOOST_TEST(reply.at("id").as_int64() == 5);
    BOOST_TEST(reply.at("data").at("watching").as_bool());
    auto const first = next();
    BOOST_TEST(first.at("op").as_string() == "event");
    BOOST_TEST(first.at("sub").as_int64() == 5);
    BOOST_TEST(first.at("data").at("n").as_int64() == 1);
    BOOST_TEST(on_server([&] { return emits.front()("thing", json::object{{"n", 2}}); }));
    BOOST_TEST(next().at("data").at("n").as_int64() == 2);
    // Other requests on the same connection meanwhile; the same id twice; a subscription asked as a command.
    say(R"({"op":"cmd","id":6,"name":"api.ping"})");
    BOOST_TEST(next().at("ok").as_bool());
    say(R"({"op":"sub","id":5,"name":"thing.watch"})");
    BOOST_TEST(next().at("error").at("code").as_string() == "conflict");
    say(R"({"op":"cmd","id":7,"name":"thing.watch"})");
    BOOST_TEST(next().at("error").at("code").as_string() == "invalid_argument");
    say(R"({"op":"sub","id":8,"name":"api.ping"})");
    BOOST_TEST(next().at("error").at("code").as_string() == "unknown_command");
    // unsub: answered, ended, nothing more is sent.
    say(R"({"op":"unsub","id":9,"sub":5})");
    auto const ended = next();
    BOOST_TEST(ended.at("id").as_int64() == 9);
    BOOST_TEST(ended.at("ok").as_bool());
    BOOST_TEST(cancelled.load() == 1);
    BOOST_TEST(!on_server([&] { return emits.front()("thing", json::object{{"n", 3}}); }));
    say(R"({"op":"unsub","id":10,"sub":5})");
    BOOST_TEST(next().at("error").at("code").as_string() == "not_found");

    // Under a steady flow of events, an unsub is read and answered all the same.
    say(R"({"op":"sub","id":20,"name":"thing.watch"})");
    BOOST_TEST(next().at("id").as_int64() == 20);
    BOOST_REQUIRE_EQUAL(on_server([&] { return emits.size(); }), 2U);
    std::atomic<bool> pumping{true};
    std::function<void()> pump = [&] {
        if (!pumping)
            return;
        static_cast<void>(emits[1]("thing", json::object{{"chunk", std::string(16 * 1024, 'p')}}));
        asio::post(server_io, pump);
    };
    asio::post(server_io, pump);
    say(R"({"op":"unsub","id":21,"sub":20})");
    bool answered = false;
    auto const until = std::chrono::steady_clock::now() + std::chrono::seconds{20};
    while (!answered && std::chrono::steady_clock::now() < until)
    {
        auto const line = next();
        answered = line.at("op").as_string() == "reply" && line.at("id").as_int64() == 21;
    }
    BOOST_TEST(answered);
    pumping = false;
    BOOST_TEST(cancelled.load() == 2);
    on_server([] { return true; }); // the pump has stopped

    // A client that does not read: events are dropped (emit false), the server goes on answering others; still full
    // after the stall limit, it is disconnected and its subscription ends.
    server.set_stall_limit(std::chrono::milliseconds{300});
    asio::local::stream_protocol::socket idle{io};
    connect(idle, path);
    asio::write(idle, asio::buffer(std::string{R"({"op":"sub","id":1,"name":"thing.watch"})"} + "\n"));
    BOOST_REQUIRE(on_server([&] { return true; }));
    for (int i = 0; i < 100 && on_server([&] { return emits.size(); }) < 3; ++i)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds{20});
        on_server([] { return true; });
    }
    BOOST_REQUIRE_EQUAL(on_server([&] { return emits.size(); }), 3U);
    auto const refused = on_server([&] {
        int count = 0;
        std::string const big(64 * 1024, 'x');
        for (int i = 0; i < 200; ++i)
            count += emits[2]("thing", json::object{{"big", big}}) ? 0 : 1;
        return count;
    });
    BOOST_TEST(refused > 0);
    say(R"({"op":"cmd","id":11,"name":"api.ping"})");
    while (true) // the events of sub 20 sent before its end may still come first
    {
        auto const line = next();
        if (line.at("op").as_string() == "reply")
        {
            BOOST_TEST(line.at("id").as_int64() == 11);
            BOOST_TEST(line.at("ok").as_bool());
            break;
        }
    }
    std::this_thread::sleep_for(std::chrono::milliseconds{400});
    BOOST_TEST(!on_server([&] { return emits[2]("thing", json::object{{"n", 4}}); }));
    for (int i = 0; i < 100 && cancelled.load() < 3; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds{20});
    BOOST_TEST(cancelled.load() == 3); // disconnected: its subscription ended
    idle.close();
    socket.close();
    asio::post(server_io, [&] { server.stop(); });
    guard.reset();
    running.thread.join();
}

BOOST_AUTO_TEST_CASE(a_long_path_is_reached_from_its_directory)
{
    TempDir dir;
    auto deep = dir.path();
    while (deep.native().size() < 120)
        deep /= "a_rather_long_directory_name";
    std::filesystem::create_directories(deep);
    auto const path = deep / "login.sock";
    Running running{path};
    BOOST_TEST((probe_socket(path) == SocketState::answers));
    SocketName const name{path};
    BOOST_REQUIRE(name.ok());
    BOOST_TEST(name.name() == "login.sock");
}

BOOST_AUTO_TEST_SUITE_END()

// A reply that comes just when nobody waits for it any more: Windows still writes it where the read was asked to.
BOOST_AUTO_TEST_CASE(a_reply_at_the_very_end_of_the_wait_touches_nothing)
{
    cm::test::TempDir const dir{"cm_admin_late"};
    auto const path = cm::admin::socket_path(dir, cm::admin::Service::store);
    boost::asio::io_context io;
    using local = boost::asio::local::stream_protocol;
    local::acceptor acceptor{io};
    {
        cm::admin::SocketName const name{path};
        BOOST_REQUIRE(name.ok());
        acceptor.open(local{});
        acceptor.bind(local::endpoint{name.name()});
        acceptor.listen();
    }
    constexpr int rounds = 150;
    std::thread server{[&] {
        std::string const reply = R"({"op":"reply","id":1,"ok":true,"data":")" + std::string(3000, 'x') + "\"}\n";
        for (int i = 0; i < rounds; ++i)
        {
            boost::system::error_code error;
            auto client = acceptor.accept(error);
            // In pieces, around the end of the wait.
            auto const until = std::chrono::steady_clock::now() + std::chrono::milliseconds{40};
            std::this_thread::sleep_for(std::chrono::milliseconds{5});
            for (std::size_t at = 0; !error && std::chrono::steady_clock::now() < until; at = (at + 1) % (reply.size() - 1))
                boost::asio::write(client, boost::asio::buffer(&reply[at], 1), error);
        }
    }};
    int late = 0;
    for (int i = 0; i < rounds; ++i)
    {
        auto const answer = cm::admin::ask(dir, cm::admin::Service::store, {1, "status", {}}, std::chrono::milliseconds{15});
        late += answer ? 0 : 1;
        // What was just freed is used again: a write there is seen.
        std::vector<std::string> used;
        for (std::size_t size = 64; size < 8192; size *= 2)
            used.emplace_back(size, 'u');
        for (auto const& text : used)
            BOOST_REQUIRE(text.find_first_not_of('u') == std::string::npos);
    }
    server.join();
    BOOST_TEST(late == rounds);
}
