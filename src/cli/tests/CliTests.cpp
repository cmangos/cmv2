// SPDX-License-Identifier: MIT
// Where a command goes, how replies are shown, the logs followed.
#define BOOST_TEST_MODULE cm_cli
#include <boost/test/included/unit_test.hpp>

#include "Commands.h"
#include "cli/Cli.h"

#include <cm/admin/ApiServer.h>
#include <cm/admin/Commands.h>
#include <cm/admin/Dispatcher.h>
#include <cm/admin/Generic.h>
#include <cm/admin/Services.h>
#include <cm/log/Log.h>
#include <cm/test/TempDir.h>

#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/post.hpp>
#include <boost/json/parse.hpp>
#include <boost/json/serialize.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <csignal>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace cli = cm::cli;
using namespace cm::cli::test;
using cm::admin::Service;
namespace json = boost::json;

namespace
{

CommandSpec const& command(std::string_view wanted)
{
    auto const* found = cm::admin::find_command(table, wanted);
    BOOST_REQUIRE(found != nullptr);
    return *found;
}

std::string routed(std::initializer_list<char const*> list, std::optional<Service> service = std::nullopt)
{
    auto const all = words(list);
    auto const where = cli::route(all, service);
    if (!where)
        return "error: " + where.error();
    if (where->every)
        return "every";
    return std::string{cm::admin::to_string(where->service)} + (where->generic ? " generic" : "");
}

} // namespace

BOOST_AUTO_TEST_SUITE(routing)

BOOST_AUTO_TEST_CASE(each_domain_goes_to_its_service)
{
    BOOST_TEST(routed({"account", "create", "bob"}) == "login");
    BOOST_TEST(routed({"realm", "setting", "set"}) == "login");
    BOOST_TEST(routed({"placement", "list"}) == "login");
    BOOST_TEST(routed({"char", "show", "Maria"}) == "store");
    BOOST_TEST(routed({"store", "leases"}) == "store");
    BOOST_TEST(routed({"channel", "list"}) == "social");
    BOOST_TEST(routed({"service", "restart", "store"}) == "supervisor");
    // Named when the service agrees.
    BOOST_TEST(routed({"account", "list"}, Service::login) == "login");
    BOOST_TEST(routed({"account", "list"}, Service::store) == "error: account commands are answered by login, not store");
    BOOST_TEST(routed({"frobnicate", "now"}).starts_with("error: unknown command 'frobnicate now'"));
    BOOST_TEST(routed({}).starts_with("error:"));
}

BOOST_AUTO_TEST_CASE(what_every_service_has_needs_a_name)
{
    BOOST_TEST(routed({"status"}) == "every");
    BOOST_TEST(routed({"status"}, Service::store) == "store generic");
    BOOST_TEST(routed({"setting", "list"}, Service::social) == "social generic");
    BOOST_TEST(routed({"api", "ping"}, Service::supervisor) == "supervisor generic");
    auto const unnamed = routed({"setting", "list"});
    BOOST_TEST(unnamed.contains("which? --service supervisor|login|store|social|web"), unnamed);
    BOOST_TEST(routed({"api", "ping"}).starts_with("error: api commands"));
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_CASE(usage_lines)
{
    BOOST_TEST(cli::usage_line(command("service.database")) == "cm service database <name> [location] [--secret [secret]]");
    BOOST_TEST(cli::usage_line(command("account.erase")) == "cm account erase <name> [--yes]");
    BOOST_TEST(cli::usage_line(command("ban.lift")) == "cm ban lift <kind> <target>");
    BOOST_TEST(cli::usage_line(command("ban.account")) == "cm ban account <name> <duration> [reason...]");
    BOOST_TEST(cli::usage_line(command("account.create")).find("[--expansion <classic|vanilla|tbc|wotlk>]") !=
               std::string::npos);
    BOOST_TEST(cli::usage_line(command("setting.get")) == "cm setting get <key> --service <name>");
    BOOST_TEST(cli::usage_line(command("status")) == "cm status [--brief <on|off>]");
}

BOOST_AUTO_TEST_SUITE(output)

BOOST_AUTO_TEST_CASE(replies_for_people)
{
    auto const text = cli::render(command("account.show"), json::parse(R"({"name":"BOB","banned":true,"flags":[],"tags":["a","b"],
        "bans":[{"id":3,"expires_at":null,"note":[{"x":1}]},{"id":4,"expires_at":1766070000,"reason":"spam"}],"mute_until":null,
        "guild":{"name":"Them"}})"));
    BOOST_TEST(text.contains("name:        BOB\n"), text);
    BOOST_TEST(text.contains("banned:      yes\n"), text);
    BOOST_TEST(text.contains("tags:        a b\n"), text);
    BOOST_TEST(text.contains("mute_until:  -\n"), text);
    BOOST_TEST(text.contains("bans:\n  id  expires_at           reason\n  3   permanent\n  4   " + cli::local_time(1766070000) + "  spam\n"), text);
    BOOST_TEST(text.contains("guild:\n  name:  Them\n"), text);

    // Text from elsewhere never drives the terminal.
    BOOST_TEST(cli::render(command("account.show"), json::parse("{\"name\":\"a\\u001b[2J\\nb\"}")) == "name:  a\\e[2J\\nb\n");

    BOOST_TEST(cli::render(command("setting.set"), json::parse(R"({"key":"login.port","value":"3725","applies":"next_start"})"))
                   .contains("next start"));
    BOOST_TEST(cli::render(command("setting.list"), json::parse(R"({"settings":[],"unknown":["old.one"]})")) ==
               "(none)\nunknown to this version (ignored): old.one\n");
    BOOST_TEST(cli::render(command("api.ping"), json::parse(R"({"pong":true,"service":"store"})")) == "store answers\n");
    BOOST_TEST(cli::render(command("api.ping"), json::value(nullptr)).empty());

    CommandSpec const list{"service.list", "", {}, false};
    auto const services = cli::render(list, json::parse(R"({"services":[{"service":"store","state":"ready","pid":42,"history":[{"at":1}],
        "held":false}]})"));
    BOOST_TEST(services.starts_with("service  state  pid"), services);
    BOOST_TEST(services.contains("store    ready  42"), services);
    BOOST_TEST(!services.contains("history"), services);
}

// The rows of a table of the rules, whichever its columns: the original beside, in one cell.
BOOST_AUTO_TEST_CASE(the_rows_of_the_rules_for_people)
{
    CommandSpec const rows{"rule.rows", "", {}, false};
    auto const text = cli::render(rows, json::parse(R"({"table":"class_level","total":2,"rows":[{"row":"1/1/9","health":80,"mana":0},
        {"row":"1/1/10","health":90,"mana":5,"changed":["health","mana"],"original":[89,0],"by":["administrator cyb"],"changes":[{"by":"administrator cyb","sets":90}]}]})"));
    BOOST_TEST(text.contains("  row     health  mana  changed      original  by\n"), text);
    BOOST_TEST(text.contains("  1/1/9   80      0\n"), text);
    BOOST_TEST(text.contains("  1/1/10  90      5     health mana  89 0      administrator cyb\n"), text);
}

BOOST_AUTO_TEST_CASE(accounts_bans_and_realms_for_people)
{
    auto const show = [](std::string_view command, char const* reply) {
        return cli::render(CommandSpec{command, "", {}, false}, json::parse(reply));
    };
    // Expansions and realm types by name, a number without a name as it is.
    auto const account = show("account.show", R"({"name":"BOB","clients":["classic","tbc"],"banned":true,
        "bans":[{"id":3,"expires_at":null,"reason":"spam"}],"mute_until":null})");
    BOOST_TEST(account.contains("clients:     classic tbc\n"), account);
    BOOST_TEST(account.contains("bans:\n  id  expires_at  reason\n  3   permanent   spam\n"), account);
    BOOST_TEST(show("realm.set", R"({"expansion":7,"type":12})") == "expansion:  7\ntype:       12\n");

    BOOST_TEST(show("account.list", R"({"total":12,"accounts":[{"id":1,"name":"BOB","gm":0,"clients":["any"],"locked":false,"totp":true,
        "banned":false,"last_logon_at":null}]})") ==
               "id  name  gm  clients  banned  locked  totp  last_logon_at\n"
               "1   BOB   0   any      no      no      yes   -\n"
               "1 shown, 12 matching\n");
    BOOST_TEST(show("realm.list", R"({"realms":[{"id":1,"name":"Orchard","expansion":1,"type":1,"timezone":1,"address":"127.0.0.1",
        "port":8085,"served_builds":[8606],"online":true,"state":"normal","players":7,"max_players":0,"allowed_security":0},{"id":2,"name":"Ashwood","expansion":0,"type":8,
        "address":"h","port":1,"served_builds":[5875,6005],"online":false,"state":"full","players":300,"max_players":300,"allowed_security":2}]})") ==
               "id  name     expansion  type   address    port  served_builds  online  state   players  max_players  allowed_security\n"
               "1   Orchard  tbc        pvp    127.0.0.1  8085  8606           yes     normal  7        0            0\n"
               "2   Ashwood  classic    rppvp  h          1     5875 6005      no      full    300      300          2\n");
    BOOST_TEST(show("realm.list", R"({"realms":[{"id":1,"name":"Orchard","motd":"Hi\nBob"},{"id":2,"name":"Ashwood","motd":""}]})").ends_with("\nmessage of the day of Orchard: Hi\\nBob\n"));
    BOOST_TEST(show("ban.list", R"({"accounts":[{"id":3,"account":"BOB","expires_at":null}],"ips":[]})") ==
               "Account bans:\n  id  account  expires_at\n  3   BOB      permanent\nAddress bans:\n  (none)\n");
    BOOST_TEST(show("account.history", R"({"id":1,"name":"BOB","logons":[{"at":null,"ip":"10.0.0.1","client":"tbc"}],"bans":[],"others":[]})").starts_with("Logons:\n"));
    BOOST_TEST(show("ban.list", R"({"ips":[{"ip":"10.0.0.1","reason":"flood"}]})") ==
               "Address bans:\n  ip        reason\n  10.0.0.1  flood\n");
    BOOST_TEST(show("realm.setting.set", R"({"key":"rate.xp.kill","value":"2","applies":"live_or_next_start"})")
                   .contains("live where it can, otherwise at its next start"));

    BOOST_TEST(show("account.totp", R"({"name":"BOB","totp":true,"secret":"S","uri":"otpauth://x"})").contains("only this once"));
    BOOST_TEST(show("account.totp", R"({"name":"BOB","totp":false})") == "name:  BOB\ntotp:  no\n");
}

BOOST_AUTO_TEST_CASE(status_of_every_service_in_one_view)
{
    using State = cli::ServiceState::State;
    std::array<cli::ServiceState, 4> states{};
    for (std::size_t i = 0; i < states.size(); ++i)
        states[i].service = cm::admin::all_services[i];
    states[0].state = State::running;
    states[0].status = json::parse(R"({"version":"cm 0.1.0","pid":42,"uptime":3700,"services":[{"service":"login","state":"ready"},
        {"service":"store","state":"crashed","detail":"code 3"},{"service":"social","state":"stopped","held":true}]})").as_object();
    states[1].state = State::running;
    states[1].status = json::parse(R"({"login":{"port":3724}})").as_object();
    states[2].state = State::no_answer;
    states[2].detail = "no answer from store within 5 s";
    states[3].socket = "/d/social.sock";
    states[3].detail = "no socket /d/social.sock";

    auto const text = cli::render_status("/d", states);
    BOOST_TEST(text.contains("  supervisor  running, cm 0.1.0, pid 42, up 1h 1m\n"), text);
    BOOST_TEST(text.contains("  login       running\n"), text);
    BOOST_TEST(text.contains("  store       no answer (no answer from store within 5 s); crashed: code 3\n"), text);
    BOOST_TEST(text.contains("  social      not running (no socket /d/social.sock); held stopped: cm service start social\n"), text);
    BOOST_TEST(!text.contains("HALTED"), text);

    BOOST_TEST(!text.contains("No character"), text);
    states[1].status["no_creation"] = json::parse(R"([{"version":"tbc","why_not":"nothing there. Run: cm_extract --client X"}])");
    auto const lacks = cli::render_status("/d", states);
    BOOST_TEST(lacks.contains("No character can be created on the realms of tbc: nothing there. Run: cm_extract --client X\n"), lacks);

    states[0].status["reset"] = json::object{{"waits_for_administrator", true}};
    BOOST_TEST(cli::render_status("/d", states).contains("HALTED"));

    auto const data = cli::status_json("/d", states).at("services");
    BOOST_TEST(data.at("login").at("state").as_string() == "running");
    BOOST_TEST(data.at("login").at("status").at("login").at("port").as_int64() == 3724);
    BOOST_TEST(data.at("store").at("state").as_string() == "no_answer");
    BOOST_TEST(data.at("social").at("state").as_string() == "not_running");
    BOOST_TEST(data.at("social").at("detail").as_string() == "no socket /d/social.sock");
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(logs)

BOOST_AUTO_TEST_CASE(targets)
{
    BOOST_TEST(json::serialize(cli::parse_log_target("all").value()) == "{}");
    BOOST_TEST(json::serialize(cli::parse_log_target("store").value()) == R"({"process":"store"})");
    BOOST_TEST(cli::parse_log_target("node").error().contains("unknown target 'node'"));
}

BOOST_AUTO_TEST_CASE(followed_lines_cannot_fake_others)
{
    cli::LogFollowPrinter printer;
    auto const followed = json::parse(R"({"process":"store","kind":"followed","configured":"info","effective":"info"})").as_object();
    BOOST_TEST(printer.render(followed) == "store       -- followed\n");
    BOOST_TEST(printer.render(followed) == "store       -- followed again\n");

    json::object lines{{"process", "store"}, {"kind", "lines"}, {"lost", 3}};
    lines["lines"] = json::array{json::object{{"time_ms", 1766070000123}, {"level", "warning"},
        {"text", "bad\nlogin  2026-12-18 00:00:00.000 error  fake\x1B[2J\xC2\x9B"}}};
    auto const shown = printer.render(lines);
    BOOST_TEST(shown == "store       -- 3 lines lost\nstore       " + cli::local_time(1766070000) +
                            ".123 warning bad\\nlogin  2026-12-18 00:00:00.000 error  fake\\e[2J\\u009B\n");

    auto const render = [&](char const* event) { return printer.render(json::parse(event).as_object()); };
    BOOST_TEST(render(R"({"process":"store","kind":"ended"})") == "store       -- ended\n");
    BOOST_TEST(render(R"({"process":"store","kind":"unlinked"})").contains("its link is gone"));
    BOOST_TEST(render(R"({"process":"store","kind":"failed","detail":"no\nanswer"})").contains("cannot be followed: no\\nanswer"));
}

// A follow ends with code 0 when it is asked to, and its subscription with it, while lines still come. Against a supervisor played
// here, whose thread checks nothing itself: Boost.Test is for one thread.
constexpr std::array follow_args{ArgSpec{.name = "process", .type = ArgType::text, .help = "a process", .max_length = 16},
    ArgSpec{.name = "level", .type = ArgType::text, .help = "a level", .max_length = 16}};
constexpr std::array<CommandSpec, 1> fake_commands{{{"log.follow", "follow", follow_args, false}}};
constexpr auto fake_table = cm::admin::with_generic_commands(fake_commands);

BOOST_AUTO_TEST_CASE(a_follow_ends_when_it_is_told_to)
{
    cm::test::TempDir const dir{"cm_cli_follow"};
    boost::asio::io_context io;
    cm::admin::Dispatcher dispatcher{"supervisor", fake_table};
    std::atomic<int> cancelled{0};
    std::string asked; // written before the signal, read once the server has ended
    dispatcher.add_subscription("log.follow",
        [&](cm::admin::Args const& args, cm::admin::Caller const&, cm::admin::Dispatcher::Emit const& emit,
            cm::admin::Dispatcher::Subscribed const& subscribed) {
            asked = std::format("{} {}", args.text("process").value_or(""), args.text("level").value_or(""));
            subscribed(json::object{{"processes", json::array{"store"}}}, [&cancelled] { ++cancelled; });
            emit("log", json::parse(R"({"process":"store","kind":"followed"})"));
            (void)std::raise(SIGINT); // taken by the follow, which waits for it since before it connected
            for (int i = 0; i < 20; ++i)
                emit("log", json::parse(R"({"process":"store","kind":"lines","lines":[{"time_ms":1,"level":"info","text":"late"}]})"));
        });
    cm::log::Log quiet;
    cm::admin::ApiServer api{io, dispatcher, quiet};
    BOOST_REQUIRE(api.listen(cm::admin::socket_path(dir, Service::supervisor)).has_value());
    auto guard = boost::asio::make_work_guard(io);
    std::thread thread{[&io] { io.run(); }};

    cli::Options options;
    options.data_dir = dir;
    BOOST_TEST(cli::run_log_follow(words({"store", "--level", "detail"}), options) == 0);
    for (int i = 0; i < 500 && cancelled.load() == 0; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds{20});
    BOOST_TEST(cancelled.load() == 1);
    boost::asio::post(io, [&api] { api.stop(); });
    guard.reset();
    thread.join();
    BOOST_TEST(asked == "store detail");
}

BOOST_AUTO_TEST_SUITE_END()
