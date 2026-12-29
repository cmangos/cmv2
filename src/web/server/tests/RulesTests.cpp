// SPDX-License-Identifier: MIT
// The rules of the page without a socket: who may come, how often, for how long; the files; what is drawn.
#define BOOST_TEST_MODULE cm_web_rules
#include <boost/test/included/unit_test.hpp>

#include "web/server/Access.h"
#include "web/server/Pages.h"
#include "web/server/ServerMap.h"
#include "web/server/Sessions.h"

#include <cm/test/TempDir.h>

#include <boost/json/parse.hpp>
#include <boost/json/serialize.hpp>

#include <algorithm>
#include <chrono>
#include <format>
#include <fstream>
#include <set>
#include <string>
#include <vector>

using namespace cm;
using namespace cm::web;
using namespace std::chrono_literals;
namespace fs = std::filesystem;
namespace json = boost::json;
using boost::asio::ip::make_address;

BOOST_AUTO_TEST_SUITE(access_rules)

BOOST_AUTO_TEST_CASE(by_which_names_the_page_is_known)
{
    auto const names = split_names(" cm.Example.org, other ,,");
    BOOST_TEST(names == (std::vector<std::string>{"cm.example.org", "other"}), boost::test_tools::per_element());
    for (auto const* host : {"127.0.0.1:8090", "127.0.0.1", "[::1]:8090", "[::1]", "192.168.1.4:80", "localhost:8090", "LOCALHOST", "CM.example.ORG:443", "other"})
        BOOST_TEST(is_our_host(host, names), host);
    for (auto const* host : {"", "evil.example", "evil.example:8090", "127.0.0.1.evil.example", "localhost.evil.example", "xcm.example.org", "[::1", "localhost:x",
             "localhost:123456", "localhost:80:80", ":8090", "127.0.0.1@evil.example", "2130706433.evil"})
        BOOST_TEST(!is_our_host(host, names), host);
}

BOOST_AUTO_TEST_CASE(from_which_page_a_request_may_come)
{
    BOOST_TEST(is_same_origin("http://127.0.0.1:8090", "127.0.0.1:8090"));
    BOOST_TEST(is_same_origin("https://cm.example.org", "CM.example.org"));
    for (auto const* origin : {"", "null", "http://127.0.0.1:8091", "http://127.0.0.1", "http://evil.example", "http://127.0.0.1:8090.evil.example",
             "ftp://127.0.0.1:8090", "127.0.0.1:8090"})
        BOOST_TEST(!is_same_origin(origin, "127.0.0.1:8090"), origin);
    BOOST_TEST(!is_same_origin("http://", ""));
}

BOOST_AUTO_TEST_CASE(who_is_on_this_machine)
{
    BOOST_TEST(is_this_machine(make_address("127.0.0.1"), make_address("127.0.0.1")));
    BOOST_TEST(is_this_machine(make_address("127.9.9.9"), make_address("127.0.0.1")));
    BOOST_TEST(is_this_machine(make_address("::1"), make_address("::1")));
    BOOST_TEST(is_this_machine(make_address("::ffff:127.0.0.1"), make_address("::ffff:127.0.0.1")));
    BOOST_TEST(is_this_machine(make_address("192.168.1.4"), make_address("192.168.1.4"))); // by its own address
    BOOST_TEST(!is_this_machine(make_address("192.168.1.5"), make_address("192.168.1.4")));
    BOOST_TEST(!is_this_machine(make_address("::ffff:192.168.1.5"), make_address("::ffff:192.168.1.4")));
}

BOOST_AUTO_TEST_CASE(who_asks_through_a_proxy)
{
    auto const proxies = split_addresses("127.0.0.1, 10.0.0.2,fd00::1").value();
    BOOST_TEST(proxies.size() == 3U);
    BOOST_TEST(split_addresses("").value().empty());
    BOOST_TEST(split_addresses("127.0.0.1 proxy.example").error() == "'proxy.example' is not an address");
    BOOST_TEST(is_one_of(make_address("::ffff:127.0.0.1"), proxies));
    BOOST_TEST(!is_one_of(make_address("127.0.0.2"), proxies));
    auto const asks = [&](std::string const& peer, std::vector<std::string_view> const& forwarded) {
        return who_asks(make_address(peer), forwarded, proxies).to_string();
    };
    BOOST_TEST(asks("127.0.0.1", {"203.0.113.7"}) == "203.0.113.7");
    BOOST_TEST(asks("::ffff:127.0.0.1", {"2001:db8::7"}) == "2001:db8::7");
    BOOST_TEST(asks("127.0.0.1", {}) == "127.0.0.1");
    // Whatever the client said itself comes before what the proxy adds.
    BOOST_TEST(asks("127.0.0.1", {"127.0.0.1, 1.2.3.4 , 203.0.113.7"}) == "203.0.113.7");
    BOOST_TEST(asks("127.0.0.1", {"1.2.3.4", "203.0.113.7"}) == "203.0.113.7");
    BOOST_TEST(asks("127.0.0.1", {"203.0.113.7", "10.0.0.2"}) == "203.0.113.7"); // two proxies of ours
    BOOST_TEST(asks("127.0.0.1", {"203.0.113.7, unknown"}) == "127.0.0.1");
    BOOST_TEST(asks("127.0.0.1", {"10.0.0.2"}) == "10.0.0.2");
    // Not a proxy of ours: not believed.
    BOOST_TEST(asks("203.0.113.9", {"203.0.113.7"}) == "203.0.113.9");
    BOOST_TEST(who_asks(make_address("127.0.0.1"), {"203.0.113.7"}, {}).to_string() == "127.0.0.1");
}

BOOST_AUTO_TEST_CASE(places_go_to_those_who_use_them)
{
    std::vector<Held> held;
    auto const add = [&](std::string const& peer, bool may_go = true) {
        held.push_back({.peer = make_address(peer), .number = held.size(), .may_go = may_go});
    };
    auto const comes = [&](std::string const& peer) { return room_for(make_address(peer), held, 6, 3); };
    add("192.168.1.9");
    // One machine takes another address of its /64 for each connection: they count together.
    add("2001:db8:1:2::1");
    add("2001:db8:1:2::2");
    BOOST_TEST(!comes("2001:db8:1:2::3").is_refused);
    add("2001:db8:1:2::3");
    BOOST_TEST(comes("2001:db8:1:2::4").is_refused);
    BOOST_TEST(!comes("2001:db8:1:3::1").is_refused);
    BOOST_TEST(!comes("2001:db8:1:3::1").leaves.has_value()); // there is room
    add("192.168.1.8", false);
    add("192.168.1.8", false);
    // Every place is taken: the oldest of the range that holds the most, not the oldest of all.
    BOOST_TEST(comes("192.168.1.7").leaves.value_or(99) == 1U);
    BOOST_TEST(comes("::ffff:192.168.1.7").leaves.value_or(99) == 1U);
    BOOST_TEST(comes("2001:db8:1:2::4").is_refused);
    // Never one that somebody waits for.
    held[1].may_go = false;
    BOOST_TEST(comes("192.168.1.7").leaves.value_or(99) == 2U);
    for (auto& one : held)
        one.may_go = false;
    BOOST_TEST(comes("192.168.1.7").is_refused);
}

BOOST_AUTO_TEST_CASE(passwords_are_not_tried_forever)
{
    Attempts attempts;
    auto const one = make_address("192.168.1.5");
    auto now = Attempts::Clock::time_point{} + 1h;
    for (int i = 0; i < Attempts::free_tries; ++i)
        BOOST_TEST(!attempts.take(one, now).has_value());
    BOOST_TEST(attempts.take(one, now).value().count() == 60);
    BOOST_TEST(attempts.take(make_address("::ffff:192.168.1.5"), now).has_value()); // the same machine
    BOOST_TEST(!attempts.take(make_address("192.168.1.6"), now).has_value());
    // Then one a minute, not eight again.
    now += 61s;
    BOOST_TEST(!attempts.take(one, now).has_value());
    BOOST_TEST(attempts.take(one, now + 1s).has_value());
    // The right one clears them; so does a long silence.
    attempts.clear(one);
    BOOST_TEST(!attempts.take(one, now + 2s).has_value());
    BOOST_TEST(!attempts.take(one, now + 3s).has_value());

    // A whole network of IPv6 is one machine.
    for (int i = 0; i < Attempts::free_tries; ++i)
        BOOST_TEST(!attempts.take(make_address("2001:db8:1:2::" + std::to_string(i + 1)), now).has_value());
    BOOST_TEST(attempts.take(make_address("2001:db8:1:2:ffff::9"), now).has_value());
    BOOST_TEST(!attempts.take(make_address("2001:db8:1:3::1"), now).has_value());

    // Its memory has an end, and those that were just refused are not the first to go.
    for (std::uint32_t i = 0; i < 2 * Attempts::max_addresses; ++i)
        (void)attempts.take(boost::asio::ip::address_v4{0x0A000000U + i}, now + 5s);
    BOOST_TEST(attempts.size() == Attempts::max_addresses);
    (void)attempts.take(one, now + 5s + Attempts::forgotten_after);
    BOOST_TEST(attempts.size() == 1U);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(session_rules)

struct Told
{
    std::set<Sessions::Key> kept;
    int puts = 0;
    crypto::SystemRandom random;
    Sessions sessions{{.on_put = [this](Session const& one) { kept.insert(one.key); ++puts; }, .on_end = [this](Sessions::Key const& key) { kept.erase(key); }}};
};

BOOST_FIXTURE_TEST_CASE(a_token_opens_one_session_until_its_time_is_over, Told)
{
    auto const made = sessions.open(7, random, 1000).value();
    BOOST_TEST(made.token.size() == 64U);
    BOOST_TEST(sessions.open(7, random, 1000)->token != made.token);
    BOOST_TEST(sessions.find(made.token, 1001).value().account == 7);
    BOOST_TEST(puts == 2); // its use is not written each time
    BOOST_TEST(!sessions.find(std::string(64, '0'), 1001).has_value());
    BOOST_TEST(!sessions.find("", 1001).has_value());
    // Used, it lasts; not used, it ends; and it ends after a day whatever happens.
    auto now = std::int64_t{1000};
    for (int i = 0; i < 3; ++i)
        BOOST_TEST(sessions.find(made.token, now += Sessions::idle_limit / 2).has_value());
    BOOST_TEST(puts == 5);
    BOOST_TEST(!sessions.is_open(made.key, 1000 + Sessions::longest));
    BOOST_TEST(!sessions.find(made.token, 1000 + Sessions::longest).has_value());
    BOOST_TEST(!kept.contains(made.key));
    auto const idle = sessions.open(8, random, 1000).value();
    BOOST_TEST(sessions.is_open(idle.key, 1000 + Sessions::idle_limit - 1)); // a look is not a use
    BOOST_TEST(!sessions.find(idle.token, 1000 + Sessions::idle_limit).has_value());
}

BOOST_FIXTURE_TEST_CASE(sessions_end_with_their_account, Told)
{
    std::vector<Sessions::New> mine;
    for (std::size_t i = 0; i <= Sessions::per_account; ++i)
        mine.push_back(sessions.open(7, random, 1000 + static_cast<std::int64_t>(i)).value());
    auto const other = sessions.open(8, random, 1000).value();
    BOOST_TEST(!sessions.is_open(mine.front().key, 1100)); // one too many: the oldest
    BOOST_TEST(sessions.is_open(mine.back().key, 1100));
    BOOST_TEST(kept.size() == Sessions::per_account + 1);
    sessions.close_account(7);
    BOOST_TEST(!sessions.is_open(mine.back().key, 1100));
    BOOST_TEST(sessions.is_open(other.key, 1100));
    BOOST_TEST(kept.size() == 1U);

    // After a restart: those whose time is not over.
    Sessions later;
    later.load({{mine[1].key, 7, 1000, 1000}, {mine[2].key, 7, 1000, 1000 + Sessions::idle_limit}}, 1000 + Sessions::idle_limit);
    BOOST_TEST(later.size() == 1U);
    BOOST_TEST(later.find(mine[2].token, 1000 + Sessions::idle_limit).has_value());
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_CASE(only_the_files_of_a_page_are_served)
{
    cm::test::TempDir const dir{"cm_web_pages"};
    auto const write = [&](std::string const& name, std::string const& content) {
        fs::create_directories((dir / name).parent_path());
        std::ofstream{dir / name, std::ios::binary} << content;
    };
    BOOST_TEST(!read_pages(dir / "nowhere").has_value());
    write("assets/a-1f.js", "code");
    BOOST_TEST(!read_pages(dir).has_value()); // no index.html
    write("index.html", "<!doctype html>");
    write("notes.json", "{}");
    write(".env", "secret");
    auto const before = look_of(dir);
    auto const files = read_pages(dir);
    BOOST_REQUIRE_MESSAGE(files, (files ? std::string{} : files.error()));
    BOOST_TEST(files->size() == 3U);
    BOOST_TEST(files->at("/")->content == "<!doctype html>");
    BOOST_TEST(files->at("/assets/a-1f.js")->content == "code");
    BOOST_TEST(files->at("/assets/a-1f.js")->never_changes);
    BOOST_TEST(!files->at("/index.html")->never_changes);
    BOOST_TEST(look_of(dir) == before);
    write("index.html", "<!doctype html><p>");
    BOOST_TEST(look_of(dir) != before);
#ifndef _WIN32
    fs::create_symlink("/etc/hostname", dir / "host.txt");
    BOOST_TEST(!read_pages(dir)->contains("/host.txt"));
#endif
}

BOOST_AUTO_TEST_SUITE(the_map)

struct Round
{
    AllSeen seen;
    ServerMap map{2000ms};
    std::chrono::steady_clock::time_point at = std::chrono::steady_clock::time_point{} + 1h;

    Round()
    {
        for (std::size_t i = 0; i < seen.size(); ++i)
            seen.at(i).service = admin::all_services.at(i);
        says(admin::Service::supervisor, R"({"pid":1,"uptime":9,"memory_kb":2048,"stopping":false,"data_dir":"/srv/hidden",
            "database":{"engine":"SQLite","path":"/srv/supervisor.db"},"reset":{"state":"normal","era":1,"waits_for_administrator":false,"guard":"x"},
            "services":[{"service":"login","state":"ready","pid":11,"memory_mb":5,"restarts":2,"history":[{"at":5,"event":"started","pid":11}]},
                        {"service":"store","state":"ready","pid":12,"memory_mb":6},
                        {"service":"social","state":"held","pid":0,"memory_mb":0,"held":true},
                        {"service":"web","state":"ready","pid":14,"memory_mb":8}]})");
        login(100, 40);
        store(200);
        seen.at(3).answer = Seen::Answer::away;
        says(admin::Service::web, R"({"pid":14,"pages":1,"database":{"engine":"SQLite","path":"/srv/web.db"},"writer":{"health":"healthy","committed":0,"commit_us_p50":0}})");
    }
    void says(admin::Service service, std::string const& text)
    {
        auto& one = *std::ranges::find(seen, service, &Seen::service);
        one.answer = Seen::Answer::fresh;
        one.data = json::parse(text).as_object();
        one.at = at;
    }
    void login(int committed, int connections, int pid = 11, std::string const& store = "connected")
    {
        says(admin::Service::login, std::format(R"({{"pid":{},"uptime":61,"memory_kb":7000,"store":"{}","password":"never shown",
            "database":{{"engine":"SQLite","path":"/srv/login.db"}},"writer":{{"health":"healthy","waiting":3,"committed":{},"commit_us_p50":900,"commit_us_p99":1500}},
            "clients":{{"address":"0.0.0.0","port":3724,"open_connections":4,"counters":{{"connections":{},"logins":2}},"admission":{{"pending":1,"waiting":0}}}},
            "realms":[{{"realm":1,"name":"Northgate","expansion":2,"address":"127.0.0.1:8085","open":true,"online":true,"state":"locked","max_players":500,"note":"never shown"}},{{"realm":3,"name":"Ashwood"}}]}})",
            pid, store, committed, connections));
    }
    void store(int committed)
    {
        says(admin::Service::store, std::format(R"({{"pid":12,"login":"connected","database":{{"engine":"SQLite","path":"/srv/store.db"}},
            "realms":[{{"realm":1,"expansion":2,"database":"common","ready":true}},{{"realm":2,"expansion":1,"database":"mysql://cm:***@h:3306/two","ready":false,"why_not":"away"}}],
            "databases":[{{"database":"/srv/store.db","common":true,"health":"healthy","waiting":0,"committed":{0},"commit_us_p50":100,"commit_us_p99":200}},
                         {{"database":"mysql://cm:***@h:3306/two","common":false,"health":"closed","waiting":0,"committed":0,"commit_us_p50":0,"commit_us_p99":0}}]}})", committed));
    }
    json::object draw() { return map.draw(seen); }
    static json::object named(json::object const& drawn, std::string_view list, std::string_view key, std::string_view name)
    {
        for (auto const& one : drawn.at(list).as_array())
            if (one.at(key).as_string() == name)
                return one.as_object();
        BOOST_FAIL("no " << name);
        return {};
    }
};

BOOST_FIXTURE_TEST_CASE(each_box_has_what_is_known, Round)
{
    auto const drawn = draw();
    BOOST_TEST(drawn.at("supervisor").at("state").as_string() == "ready");
    auto const login_box = named(drawn, "services", "name", "login");
    BOOST_TEST(login_box.at("state").as_string() == "ready");
    BOOST_TEST(login_box.at("memory_kb").as_int64() == 7000); // its own word, more recent
    BOOST_TEST(login_box.at("restarts").as_int64() == 2);
    auto const social = named(drawn, "services", "name", "social");
    BOOST_TEST(social.at("state").as_string() == "held");
    BOOST_TEST(social.at("answer").as_string() == "away");
    BOOST_TEST(!social.contains("memory_kb")); // absent, not zero
    BOOST_TEST(drawn.at("databases").as_array().size() == 5U); // social has none
    auto const common = named(drawn, "databases", "path", "/srv/store.db");
    BOOST_TEST(common.at("realms").as_array().size() == 1U);
    BOOST_TEST(common.at("realms").at(0).at("realm").as_int64() == 1);
    BOOST_TEST(common.at("realms").at(0).at("name").as_string() == "Northgate"); // login says it
    auto const two = named(drawn, "databases", "path", "mysql://cm:***@h:3306/two");
    BOOST_TEST(two.at("engine").as_string() == "MySQL");
    BOOST_TEST(two.at("health").as_string() == "closed");
    BOOST_TEST(two.at("realms").at(0).at("why_not").as_string() == "away");
    BOOST_TEST(!two.at("realms").at(0).as_object().contains("name")); // login has no such realm: not the name of another
    BOOST_TEST(!two.contains("commit_us_p50")); // nothing was written: no time was measured
    BOOST_TEST(drawn.at("clients").at("open").as_int64() == 4);
    BOOST_TEST(drawn.at("login_store").as_string() == "up");
    auto const& realms = drawn.at("realms").as_array();
    BOOST_TEST_REQUIRE(realms.size() == 2U); // those of login
    BOOST_TEST(realms.at(0).at("state").as_string() == "locked");
    BOOST_TEST(realms.at(0).at("ready").as_bool());
    BOOST_TEST(!realms.at(1).as_object().contains("ready")); // the store does not know it
    // Only what is named goes out.
    auto const text = json::serialize(drawn);
    BOOST_TEST(!text.contains("never shown"));
    BOOST_TEST(!text.contains("/srv/hidden"));
}

BOOST_FIXTURE_TEST_CASE(the_relay_and_what_it_lacks, Round)
{
    BOOST_TEST(draw().at("login_relay").as_string() == "unknown");
    says(admin::Service::relay, R"({"pid":15,"state":"ready","login":"connected","clients":{"at_characters":3,"sessions":9,"turned_away":1,"proving":2},
        "no_creation":[{"version":"tbc","why_not":"run cm_extract"}],"address":"never shown"})");
    seen.at(1).data["relay"] = "connected";
    seen.at(1).data["realms"].at(1).as_object()["no_door"] = "its port is taken";
    auto drawn = draw();
    BOOST_TEST(drawn.at("login_relay").as_string() == "up");
    auto const box = named(drawn, "services", "name", "relay");
    BOOST_TEST(box.at("at_characters").as_int64() == 3);
    BOOST_TEST(box.at("no_creation").at(0).at("why_not").as_string() == "run cm_extract");
    BOOST_TEST(!json::serialize(drawn).contains("never shown"));
    BOOST_TEST(named(drawn, "realms", "name", "Ashwood").at("why_not").as_string() == "its port is taken");
    BOOST_TEST(!named(drawn, "realms", "name", "Northgate").contains("why_not"));
    seen.at(1).data["relay"] = "not connected";
    BOOST_TEST(draw().at("login_relay").as_string() == "down");
}

BOOST_FIXTURE_TEST_CASE(the_map_and_who_is_in_its_worlds, Round)
{
    BOOST_TEST(draw().at("relay_map").as_string() == "unknown");
    says(admin::Service::relay, R"({"pid":15,"state":"ready","login":"connected","map":"connected"})");
    says(admin::Service::map, R"({"pid":16,"state":"ready","login":"connected","relay":"connected","port":12345,"players":2,"entered":7,"worlds":[
        {"realm":1,"name":"Ashwood","players":2,"lacks":"run cm_extract"},{"realm":2,"name":"Northgate","players":0}]})");
    auto const drawn = draw();
    BOOST_TEST(drawn.at("relay_map").as_string() == "up");
    auto const box = named(drawn, "services", "name", "map");
    BOOST_TEST(box.at("players").as_int64() == 2);
    BOOST_TEST(box.at("entered").as_int64() == 7);
    BOOST_TEST_REQUIRE(box.at("lacks").as_array().size() == 1U);
    BOOST_TEST(box.at("lacks").at(0).at("name").as_string() == "Ashwood");
    BOOST_TEST(box.at("lacks").at(0).at("why_not").as_string() == "run cm_extract");
    BOOST_TEST(!json::serialize(drawn).contains("12345"));
    says(admin::Service::relay, R"({"pid":15,"state":"ready","login":"connected","map":"not connected"})");
    BOOST_TEST(draw().at("relay_map").as_string() == "down");
}

BOOST_FIXTURE_TEST_CASE(a_speed_is_between_two_answers_of_one_process, Round)
{
    BOOST_TEST(!named(draw(), "databases", "owner", "login").contains("per_second"));
    at += 2s;
    login(125, 41);
    auto drawn = draw();
    BOOST_TEST(named(drawn, "databases", "owner", "login").at("per_second").as_double() == 12.5);
    BOOST_TEST(drawn.at("clients").at("per_second").as_double() == 0.5);
    drawn = draw(); // the same answer again
    BOOST_TEST(named(drawn, "databases", "owner", "login").at("per_second").as_double() == 12.5);
    at += 2s;
    login(5, 1, 99); // another process: its count begins again
    BOOST_TEST(!named(draw(), "databases", "owner", "login").contains("per_second"));
    at += 2s;
    login(200, 1, 98);
    BOOST_TEST(!named(draw(), "databases", "owner", "login").contains("per_second"));
}

BOOST_FIXTURE_TEST_CASE(who_does_not_answer_is_said_and_the_others_stay, Round)
{
    (void)draw();
    seen.at(1).answer = Seen::Answer::silent;
    seen.at(1).why = "it does not answer";
    auto drawn = draw();
    auto const login_box = named(drawn, "services", "name", "login");
    BOOST_TEST(login_box.at("answer").as_string() == "silent");
    BOOST_TEST(login_box.at("state").as_string() == "ready"); // what the supervisor knows
    BOOST_TEST(!login_box.contains("uptime"));
    BOOST_TEST(!named(drawn, "databases", "owner", "login").contains("health")); // still drawn, nothing said of it
    BOOST_TEST(!drawn.contains("clients"));
    BOOST_TEST(named(drawn, "databases", "path", "/srv/store.db").at("realms").at(0).at("name").as_string() == "Northgate"); // the last it said
    BOOST_TEST(drawn.at("login_store").as_string() == "up"); // the store says so
    seen.at(2).answer = Seen::Answer::away;
    BOOST_TEST(draw().at("login_store").as_string() == "unknown");

    login(130, 42, 11, "not connected");
    BOOST_TEST(draw().at("login_store").as_string() == "down");

    // Without a supervisor, each one still says its own state.
    seen.at(0).answer = Seen::Answer::away;
    seen.at(1).data["state"] = "ready";
    drawn = draw();
    BOOST_TEST(drawn.at("supervisor").at("answer").as_string() == "away");
    BOOST_TEST(!drawn.at("supervisor").as_object().contains("state"));
    BOOST_TEST(named(drawn, "services", "name", "login").at("state").as_string() == "ready");
    BOOST_TEST(!named(drawn, "services", "name", "social").contains("state"));
}

BOOST_AUTO_TEST_SUITE_END()
