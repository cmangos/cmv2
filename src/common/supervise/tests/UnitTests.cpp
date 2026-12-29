// SPDX-License-Identifier: MIT
// The parts without network nor child processes: settings, profiles, the
// authority of the local link, the records, the watchdog.
#include <boost/test/unit_test.hpp>

#include <cm/link/Keys.h>
#include <cm/store/Database.h>
#include <cm/log/Log.h>
#include <cm/paths/Paths.h>
#include <cm/store/Tables.h>
#include <cm/supervise/ChildAuthority.h>
#include <cm/supervise/DatabaseRecords.h>
#include <cm/supervise/Platform.h>
#include <cm/supervise/Profiles.h>
#include <cm/supervise/Records.h>
#include <cm/supervise/Settings.h>
#include <cm/supervise/WatchClock.h>
#include <cm/supervise/Watchdog.h>
#include <cm/test/Server.h>
#include <cm/test/TempDir.h>

#include <boost/asio/ip/address.hpp>

#include <array>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

using namespace cm::supervise;
using namespace std::chrono_literals;
namespace fs = std::filesystem;
using namespace cm; // link:: is cm::link (an alias would clash with POSIX link())

namespace
{

link::Fingerprint new_fingerprint()
{
    auto key = link::KeyPair::generate();
    BOOST_REQUIRE(key.has_value());
    return key->fingerprint();
}

// Shown nowhere.
cm::log::Log& quiet_log()
{
    static cm::log::Log log;
    return log;
}

// A directory of the test's own, removed with this object (cm/test/TempDir.h).
struct TempDir : cm::test::TempDir
{
    TempDir() : cm::test::TempDir{"cm_supervise_unit"} {}
};

} // namespace

BOOST_AUTO_TEST_SUITE(settings)

BOOST_AUTO_TEST_CASE(defaults_without_any_stored_value)
{
    auto const made = make_settings({}, "the centre");
    BOOST_REQUIRE(made.has_value());
    BOOST_TEST(made->freeze_timeout.count() == 30'000); // the contract's 30 s
    BOOST_TEST(made->connect_timeout.count() == 30'000);
    BOOST_TEST(made->heartbeat.count() == 1'000);
    BOOST_TEST(made->restart_max_failures == 5u);
    BOOST_TEST(made->restart_window.count() == 600);
    BOOST_TEST(made->memory_alert_mb == 8'192u);
    BOOST_TEST(made->listen_port == 0u); // chosen at the first start, outside the ephemeral ports
    BOOST_TEST(setting_table().size() == 11u);
}

BOOST_AUTO_TEST_CASE(stored_values_override_and_other_keys_are_not_ours)
{
    auto const made = make_settings({{"memory.alert_mb", "100"},
                                     {"Process.Freeze_Timeout_Ms", "5000"}, // keys without case
                                     {"node.public_address", "pc1"}},       // the program's own
                                    "a node");
    BOOST_REQUIRE(made.has_value());
    BOOST_TEST(made->memory_alert_mb == 100u);
    BOOST_TEST(made->freeze_timeout.count() == 5'000);
}

BOOST_AUTO_TEST_CASE(an_invalid_stored_value_is_refused_with_the_fix)
{
    for (auto const& [key, value] : std::vector<std::pair<std::string, std::string>>{
             {"restart.max_failures", "many"}, {"restart.delay_min_ms", "-1"}, {"process.heartbeat_ms", "1"}})
    {
        auto const made = make_settings({{key, value}}, "the centre");
        BOOST_REQUIRE(!made.has_value());
        BOOST_TEST_INFO(made.error());
        BOOST_TEST(made.error().starts_with("setting " + key + ": stored value \"" + value + "\" is invalid"));
        BOOST_TEST(made.error().find("the centre setting reset " + key) != std::string::npos);
    }
}

BOOST_AUTO_TEST_CASE(values_are_kept_consistent)
{
    auto const settings = make_settings({{"process.heartbeat_ms", "1000"},
                                         {"process.freeze_timeout_ms", "100"}, // less than two heartbeats
                                         {"restart.delay_min_ms", "5000"},
                                         {"restart.delay_max_ms", "10"}},
                                        "a node");
    BOOST_REQUIRE(settings.has_value());
    BOOST_TEST(settings->freeze_timeout.count() == 2'000);
    BOOST_TEST(settings->restart_delay_max.count() == 5'000);
    BOOST_TEST(find_setting("MEMORY.alert_MB") != nullptr);
    BOOST_TEST(find_setting("node.public_address") == nullptr);
}

BOOST_AUTO_TEST_CASE(backoff_doubles_up_to_its_cap)
{
    BOOST_TEST(backoff(100ms, 1'000ms, 0).count() == 100);
    BOOST_TEST(backoff(100ms, 1'000ms, 1).count() == 200);
    BOOST_TEST(backoff(100ms, 1'000ms, 3).count() == 800);
    BOOST_TEST(backoff(100ms, 1'000ms, 4).count() == 1'000);
    BOOST_TEST(backoff(100ms, 1'000ms, 1'000'000).count() == 1'000);
    BOOST_TEST(backoff(0ms, 1'000ms, 5).count() == 0);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(profiles)

BOOST_AUTO_TEST_CASE(a_game_profile_is_made_absolute_with_its_expansion)
{
    TempDir dir;
    auto const profile = make_profile("tbc", link::ProcessKind::map, cm::paths::executable(), dir.path());
    BOOST_REQUIRE_MESSAGE(profile.has_value(), (profile.has_value() ? "" : profile.error()));
    BOOST_TEST(profile->binary.is_absolute());
    BOOST_TEST(profile->data_dir == fs::absolute(dir.path()).lexically_normal());
    BOOST_TEST(profile->binary == cm::paths::executable());
    BOOST_TEST((profile->expansion == link::Expansion::tbc)); // from its name
    auto const announced = announce(*profile);
    BOOST_TEST(announced.name == "tbc");
    BOOST_TEST((announced.kind == link::ProcessKind::map));
    BOOST_TEST(announced.capabilities.all);

    auto const relay = make_profile("front", link::ProcessKind::relay, cm::paths::executable(), dir.path(), link::Expansion::wotlk,
                                    8085);
    BOOST_REQUIRE(relay.has_value());
    BOOST_TEST(announce(*relay).game_port == 8085u);
    BOOST_TEST(!announce(*relay).capabilities.all);
}

BOOST_AUTO_TEST_CASE(a_centre_profile_has_no_expansion)
{
    TempDir dir;
    auto const store = make_profile("store", link::ProcessKind::store, cm::paths::executable(), dir.path());
    BOOST_REQUIRE(store.has_value());
    BOOST_TEST(!store->expansion.has_value());
    BOOST_TEST(!make_profile("store", link::ProcessKind::store, cm::paths::executable(), dir.path(), link::Expansion::tbc));
    BOOST_TEST(!make_profile("login", link::ProcessKind::login, cm::paths::executable(), dir.path(), std::nullopt, 3724));
}

BOOST_AUTO_TEST_CASE(bad_profiles_are_refused)
{
    TempDir dir;
    auto const file = dir.path() / "not-executable";
    std::ofstream{file} << "data";
    auto const map = link::ProcessKind::map;
    BOOST_TEST(!make_profile("bad name", map, cm::paths::executable(), dir.path(), link::Expansion::tbc).has_value());
    BOOST_TEST(make_profile("main", map, cm::paths::executable(), dir.path()).has_value()); // of the centre: it serves every realm
    BOOST_TEST(make_profile("main", map, cm::paths::executable(), dir.path(), link::Expansion::wotlk).has_value());
    BOOST_TEST(!make_profile("tbc", map, dir.path() / "missing", dir.path()).has_value());
    BOOST_TEST(!make_profile("tbc", map, file, dir.path()).has_value());
    BOOST_TEST(!make_profile("tbc", map, cm::paths::executable(), dir.path() / "missing").has_value());
    BOOST_TEST(!make_profile("tbc", map, cm::paths::executable(), file).has_value());
    BOOST_TEST(!make_profile("tbc", map, cm::paths::executable(), dir.path(), std::nullopt, 8085).has_value()); // a map has no port
}

BOOST_AUTO_TEST_CASE(names_and_kinds)
{
    BOOST_TEST(is_valid_profile_name("tbc-continents.v2_1"));
    BOOST_TEST(!is_valid_profile_name(""));
    BOOST_TEST(!is_valid_profile_name(std::string(65, 'a')));
    BOOST_TEST(!is_valid_profile_name("a/b"));
    BOOST_TEST((parse_expansion("vanilla") == link::Expansion::classic));
    BOOST_TEST(!parse_expansion("cata").has_value());
    BOOST_TEST(to_string(link::Expansion::wotlk) == "wotlk");
    for (auto const kind : {link::ProcessKind::login, link::ProcessKind::store, link::ProcessKind::social,
                            link::ProcessKind::relay, link::ProcessKind::map, link::ProcessKind::web})
    {
        BOOST_TEST((link::parse_process_kind(link::to_string(kind)) == kind));
        BOOST_TEST((link::process_kind(link::peer_role(kind)) == kind));
    }
    BOOST_TEST(!link::process_kind(link::PeerRole::node).has_value());
    BOOST_TEST(link::is_game_kind(link::ProcessKind::relay));
    BOOST_TEST(!link::is_game_kind(link::ProcessKind::social));
    BOOST_TEST(!link::is_game_kind(link::ProcessKind::web));
}

BOOST_AUTO_TEST_SUITE_END()


BOOST_AUTO_TEST_SUITE(child_authority)

BOOST_AUTO_TEST_CASE(a_token_enrols_one_identity_once)
{
    auto now = ChildAuthority::Clock::now();
    ChildAuthority authority{quiet_log(), [&] { return now; }};
    auto const key = new_fingerprint();
    auto const token = authority.invite(17, link::ProcessKind::store, 1'000ms);
    BOOST_REQUIRE(token.has_value());
    BOOST_TEST(!authority.find(key).has_value());
    auto const peer = authority.enrol(*token, key, "anything");
    BOOST_REQUIRE(peer.has_value());
    BOOST_TEST(peer->id == 17u);
    BOOST_TEST((peer->role == link::PeerRole::store));
    BOOST_TEST(peer->name == "store 17");
    BOOST_TEST(authority.find(key)->id == 17u);
    auto const again = authority.enrol(*token, new_fingerprint(), "other");
    BOOST_REQUIRE(!again.has_value());
    BOOST_TEST((again.error() == link::Refusal::used_token));

    authority.forget(17);
    BOOST_TEST(!authority.find(key).has_value());
}

BOOST_AUTO_TEST_CASE(two_identities_of_one_process)
{
    ChildAuthority authority{quiet_log()};
    auto const map = authority.invite(9, link::ProcessKind::map, 10s);
    auto const relay = authority.invite(9, link::ProcessKind::relay, 10s);
    BOOST_REQUIRE(map.has_value() && relay.has_value());
    auto const map_key = new_fingerprint();
    auto const relay_key = new_fingerprint();
    BOOST_TEST((authority.enrol(*relay, relay_key, "")->role == link::PeerRole::relay));
    BOOST_TEST((authority.enrol(*map, map_key, "")->role == link::PeerRole::map));
    BOOST_TEST(authority.find(relay_key)->id == 9u);
    authority.forget(9);
    BOOST_TEST(!authority.find(map_key).has_value());
    BOOST_TEST(!authority.find(relay_key).has_value());
}

BOOST_AUTO_TEST_CASE(expired_or_forgotten_tokens_are_refused)
{
    auto now = ChildAuthority::Clock::now();
    ChildAuthority authority{quiet_log(), [&] { return now; }};
    auto const expired = authority.invite(1, link::ProcessKind::map, 100ms);
    auto const forgotten = authority.invite(2, link::ProcessKind::map, 10s);
    BOOST_REQUIRE(expired.has_value() && forgotten.has_value());
    now += 200ms;
    BOOST_TEST((authority.enrol(*expired, new_fingerprint(), "").error() == link::Refusal::expired_token));
    authority.forget(2);
    BOOST_TEST((authority.enrol(*forgotten, new_fingerprint(), "").error() == link::Refusal::unknown_token));
}

BOOST_AUTO_TEST_CASE(pinned_keys_and_loopback_only)
{
    ChildAuthority authority{quiet_log()};
    auto const key = new_fingerprint();
    authority.pin(key, 9, link::ProcessKind::social);
    BOOST_TEST(authority.find(key)->id == 9u);
    BOOST_TEST((authority.find(key)->role == link::PeerRole::social));
    BOOST_TEST(authority.admit(boost::asio::ip::make_address("127.0.0.1")));
    BOOST_TEST(authority.admit(boost::asio::ip::make_address("::1")));
    BOOST_TEST(!authority.admit(boost::asio::ip::make_address("192.168.1.10")));
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(records)

namespace
{

// The contract of ChildStore, for every implementation.
void exercise(ChildStore& store)
{
    Profile profile{"tbc", link::ProcessKind::map, cm::paths::executable(), "/tmp", link::Expansion::tbc, 0};
    BOOST_REQUIRE(store.put_profile(profile).has_value());
    profile.binary = "/bin/true";
    BOOST_REQUIRE(store.put_profile(profile).has_value()); // replaced
    Profile const centre{"store", link::ProcessKind::store, cm::paths::executable(), "/tmp", std::nullopt, 0};
    BOOST_REQUIRE(store.put_profile(centre).has_value());
    Profile const relay{"front", link::ProcessKind::relay, cm::paths::executable(), "/tmp", link::Expansion::wotlk, 8085};
    BOOST_REQUIRE(store.put_profile(relay).has_value());
    BOOST_TEST(store.profiles()->size() == 3u);
    BOOST_TEST((store.profile("tbc")->value() == profile));
    BOOST_TEST((store.profile("store")->value() == centre));
    BOOST_TEST((store.profile("front")->value() == relay));
    BOOST_TEST(!store.profile("wotlk")->has_value());
    BOOST_TEST(*store.remove_profile("tbc"));
    BOOST_TEST(!*store.remove_profile("tbc"));

    ChildRecord child{0xFFFF'FFFF'FFFF'FF07ULL, link::ProcessKind::map, "tbc", 255, 1234, 0xFFFF'FFFF'0000'0000ULL,
                      {{link::ProcessKind::map, new_fingerprint()}, {link::ProcessKind::relay, new_fingerprint()}},
                      Restart::never, true};
    BOOST_REQUIRE(store.put_child(child).has_value());
    BOOST_REQUIRE(store.put_child({8, link::ProcessKind::store, "store", 0, 0, 0, {}, Restart::on_failure, false})
                      .has_value());
    child.pid = 4321;
    BOOST_REQUIRE(store.put_child(child).has_value()); // replaced
    auto const children = store.children();
    BOOST_REQUIRE(children->size() == 2u);
    BOOST_TEST(((*children)[0] == child || (*children)[1] == child));
    auto const service = (*children)[0].id == 8 ? (*children)[0] : (*children)[1];
    BOOST_TEST((service.restart == Restart::on_failure));
    BOOST_TEST(service.keys.empty());
    BOOST_REQUIRE(store.remove_child(8).has_value());
    BOOST_REQUIRE(store.remove_child(child.id).has_value());
    BOOST_TEST(store.children()->empty());

    BOOST_TEST(!store.listen_port()->has_value());
    BOOST_REQUIRE(store.set_listen_port(40123).has_value());
    BOOST_REQUIRE(store.set_listen_port(40124).has_value());
    BOOST_TEST(store.listen_port()->value() == 40124);
}


} // namespace

BOOST_AUTO_TEST_CASE(memory_store)
{
    MemoryChildStore store;
    exercise(store);
}

namespace
{
void on_database(cm::store::Database& db)
{
    auto const made = db.execute_script(cm::store::create_sql(db.engine(), {.tables = supervise_tables(), .indexes = {}}));
    BOOST_REQUIRE_MESSAGE(made.has_value(), (made ? std::string{} : describe(made.error())));
    DatabaseChildStore store{db};
    exercise(store);
    // Paths that are not in English.
    Profile profile;
    profile.name = "accents";
    profile.binary = fs::path{u8"/srv/Sébastien/été/cm"};
    profile.data_dir = fs::path{u8"/srv/данные"};
    BOOST_REQUIRE(store.put_profile(profile).has_value());
    auto const back = store.profile("accents");
    BOOST_REQUIRE((back && *back));
    BOOST_TEST(((*back)->binary == profile.binary));
    BOOST_TEST(((*back)->data_dir == profile.data_dir));
}
} // namespace

BOOST_AUTO_TEST_CASE(sqlite_store)
{
    auto db = cm::store::Database::open_in_memory();
    BOOST_REQUIRE(db.has_value());
    on_database(*db);
}

BOOST_AUTO_TEST_CASE(server_stores)
{
    for (auto const engine : {cm::store::Engine::mysql, cm::store::Engine::postgresql})
    {
        if (cm::test::server_url(engine).empty())
        {
            BOOST_TEST_MESSAGE("no " << to_string(engine) << " server given: left out");
            continue;
        }
        cm::test::ServerDatabase place{engine};
        auto db = cm::store::Database::connect(place.options());
        BOOST_REQUIRE(db.has_value());
        on_database(*db);
    }
    BOOST_TEST(true);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(watchdog)

BOOST_AUTO_TEST_CASE(a_silent_watch_is_stuck)
{
    Watchdog watchdog;
    auto const start = Watchdog::Clock::now();
    auto fast = watchdog.watch("fast", 100ms);
    auto slow = watchdog.watch("slow", 10s);
    BOOST_TEST(watchdog.size() == 2u);
    BOOST_TEST(!watchdog.check(start).has_value());
    auto const stuck = watchdog.check(start + 1s);
    BOOST_REQUIRE(stuck.has_value());
    BOOST_TEST(stuck->name == "fast");
    BOOST_TEST(stuck->limit.count() == 100);
    BOOST_TEST(stuck->silent.count() >= 900);
    fast.pet();
    BOOST_TEST(!watchdog.check().has_value());
}

BOOST_AUTO_TEST_CASE(a_watch_that_ends_is_forgotten)
{
    Watchdog watchdog;
    {
        auto gone = watchdog.watch("gone", 1ms);
        std::this_thread::sleep_for(5ms);
        BOOST_TEST(watchdog.check().has_value());
    }
    BOOST_TEST(!watchdog.check().has_value());
    BOOST_TEST(watchdog.size() == 0u);
    auto moved = watchdog.watch("moved", 1ms);
    Watchdog::Watch target;
    target = std::move(moved);
    std::this_thread::sleep_for(5ms);
    BOOST_TEST(watchdog.check()->name == "moved");
    target = Watchdog::Watch{};
    BOOST_TEST(!watchdog.check().has_value());
}

// Between two looks, it goes on by a step at most; never back.
BOOST_AUTO_TEST_CASE(the_clock_of_a_supervisor_stops_while_it_is_held)
{
    using namespace std::chrono_literals;
    WatchClock::Clock::time_point const start{100s};
    WatchClock clock{300ms, start};
    BOOST_TEST((clock.now(start + 100ms) == start + 100ms));
    BOOST_TEST((clock.now(start + 400ms) == start + 400ms)); // a step
    BOOST_TEST(!clock.held_until().has_value());
    BOOST_TEST((clock.now(start + 10'400ms) == start + 700ms)); // held for 10 s
    BOOST_TEST((clock.held_until().value() == start + 10'400ms));
    BOOST_TEST((clock.now(start + 10'500ms) == start + 800ms));
    BOOST_TEST((clock.now(start + 10'450ms) == start + 800ms));
    // Always late: it goes on all the same.
    auto real = start + 11s;
    auto const before = clock.now(real);
    for (int i = 0; i < 10; ++i)
        static_cast<void>(clock.now(real += 1s));
    BOOST_TEST((clock.now(real) - before == 3s));
}

BOOST_AUTO_TEST_SUITE_END()
