// SPDX-License-Identifier: MIT
// The commands of the login service behind their dispatcher (cm_admin_fuzz_api fuzzes the envelope and the dispatcher alone): over
// a fresh database in memory, every line gets one line of valid JSON, whatever the command and its arguments.
//
// Run with the dictionary of command and argument names, and the starting corpus (one valid request per file, kept valid by
// cm_login_api_tests) as a second directory:
//     cm_login_fuzz_admin -dict=src/login/api/fuzz/admin.dict <corpus> src/login/api/fuzz/seeds
#include "login/api/Admin.h"
#include "login/api/Commands.h"
#include "login/db/Database.h"
#include "login/protocol/MemorySources.h"

#include <cm/admin/Dispatcher.h>
#include <cm/admin/Envelope.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

using namespace cm::login;

namespace
{

void check_reply(std::string const& reply)
{
    if (reply.empty() || reply.back() != '\n' || reply.find('\n') != reply.size() - 1)
        __builtin_trap();
    if (!cm::admin::parse_reply(std::string_view{reply}.substr(0, reply.size() - 1)))
        __builtin_trap();
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    std::string_view const line{reinterpret_cast<const char*>(data), size};

    // The whole path, on a fresh database holding one account and one realm to act on.
    auto db = cm::store::Database::open_in_memory();
    if (!db || !db::migrate(*db, "fuzz", 1'800'000'000))
        __builtin_trap();
    auto settings = db::load_settings(*db);
    if (!settings)
        __builtin_trap();
    ManualClock clock{1'800'000'000};
    cm::crypto::SeededRandom random{size};
    api::AdminContext context{.db = *db, .settings = *settings, .clock = clock, .random = random};
    cm::admin::Dispatcher dispatcher{"login", api::login_commands()};
    api::add_admin_commands(dispatcher, context);
    cm::admin::Caller const caller{"fuzz"};
    auto const ask = [&](std::string_view request) {
        int answers = 0;
        dispatcher.handle_line_async(request, caller, [&](std::string const& reply) {
            ++answers;
            check_reply(reply);
        });
        if (answers != 1)
            __builtin_trap();
    };
    ask(R"({"op":"cmd","id":1,"name":"account.create","args":{"name":"bob","password":"pw"}})");
    ask(R"({"op":"cmd","id":2,"name":"realm.create","args":{"name":"Fuzz"}})");

    ask(line);
    return 0;
}
