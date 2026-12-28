// SPDX-License-Identifier: MIT
// The local API's messages, from the bytes of one line to the reply: the parser never crashes and never accepts a
// request that does not encode back to itself; a dispatcher over a table with every type of argument and the generic
// commands (settings over a database in memory) always answers with one line of valid JSON.
//
// Run with the dictionary of command and argument names: cm_admin_fuzz_api -dict=src/common/admin/fuzz/api.dict
#include <cm/admin/Commands.h>
#include <cm/admin/Dispatcher.h>
#include <cm/admin/Envelope.h>
#include <cm/admin/Generic.h>

#include <cm/store/Database.h>
#include <cm/store/Settings.h>

#include <boost/json/object.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace
{

using namespace cm::admin;
namespace json = boost::json;

constexpr std::array<Choice, 2> colours{{{"red", 1}, {"blue", 2}}};
constexpr std::array every_type{
    ArgSpec{.name = "name", .type = ArgType::text, .help = "a text", .required = true, .positional = true, .max_length = 16},
    ArgSpec{.name = "secret", .type = ArgType::password, .help = "a password", .max_length = 16},
    ArgSpec{.name = "count", .type = ArgType::integer, .help = "an integer", .min = -5, .max = 1000},
    ArgSpec{.name = "flag", .type = ArgType::boolean, .help = "a boolean"},
    ArgSpec{.name = "colour", .type = ArgType::choice, .help = "a choice", .min = 1, .max = 2, .choices = colours},
    ArgSpec{.name = "for", .type = ArgType::duration, .help = "a duration"},
    ArgSpec{.name = "rest", .type = ArgType::text, .help = "the rest", .positional = true, .rest = true}};
constexpr std::array<CommandSpec, 2> own{{
    {"thing.do", "every type of argument", every_type, true},
    {"thing.list", "no argument", {}, false},
}};
constexpr auto table = with_generic_commands(own);

constexpr std::array<std::string_view, 3> levels{"low", "mid", "high"};
constexpr std::array<cm::store::SettingDef, 3> settings_defs{{
    {.key = "a.port", .type = cm::store::SettingType::integer, .default_value = "1", .description = "x", .min = 0,
        .max = 65535},
    {.key = "a.flag", .type = cm::store::SettingType::boolean, .default_value = "false", .description = "x"},
    {.key = "a.level", .type = cm::store::SettingType::text, .default_value = "mid", .description = "x",
        .choices = levels},
}};

void check_reply(std::string const& reply)
{
    if (reply.empty() || reply.back() != '\n' || reply.find('\n') != reply.size() - 1)
        __builtin_trap();
    if (!parse_reply(std::string_view{reply}.substr(0, reply.size() - 1)))
        __builtin_trap();
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    std::string_view const line{reinterpret_cast<const char*>(data), size};

    auto const request = parse_request(line);
    if (request)
    {
        auto const encoded = encode_request(*request);
        auto const back = parse_request(std::string_view{encoded}.substr(0, encoded.size() - 1));
        if (!back || back->name != request->name || back->args != request->args || back->id != request->id)
            __builtin_trap();
    }
    else if (request.error().error.code.empty() || request.error().error.message.empty())
        __builtin_trap();

    auto db = cm::store::Database::open_in_memory();
    if (!db || !db->execute_script("CREATE TABLE setting (setting_key TEXT PRIMARY KEY NOT NULL, value TEXT NOT NULL, "
                                   "updated_at INTEGER NOT NULL) STRICT, WITHOUT ROWID"))
        __builtin_trap();
    auto settings = cm::store::Settings::load(*db, settings_defs);
    if (!settings)
        __builtin_trap();

    Dispatcher dispatcher{"cm_fuzz", table};
    dispatcher.add("thing.do", [](Args const& args, Caller const&) -> Result { return args.values(); });
    dispatcher.add("thing.list", [](Args const&, Caller const&) -> Result { return json::object{}; });
    add_setting_commands(dispatcher, SettingsContext{.db = *db, .settings = *settings, .now = [] { return 1; },
                                         .applies_live = {}, .on_changed = {}});
    add_status_command(dispatcher, StatusContext{.db = &*db, .schema = {}, .service_part = {}});
    std::vector<std::string> observed;
    dispatcher.set_observer([&observed](CommandSpec const& command, Args const& args, Caller const&, Result const&) {
        // Passwords never reach the observer.
        if (args.has("secret"))
            __builtin_trap();
        observed.emplace_back(command.name);
    });
    check_reply(dispatcher.handle_line(line, Caller{"fuzz"}));
    return 0;
}
