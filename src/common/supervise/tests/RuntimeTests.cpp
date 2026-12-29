// SPDX-License-Identifier: MIT
// The centre's keys on disk (CentreKeys.h) and a service's runtime (ServiceRuntime.h), alone and with a launch block.
#include <boost/test/unit_test.hpp>

#include <cm/link/Authority.h>
#include <cm/paths/Private.h>
#include <cm/supervise/CentreKeys.h>
#include <cm/supervise/ServiceRuntime.h>
#include <cm/test/TempDir.h>

#include <array>
#include <filesystem>
#include <thread>
#include <variant>

using namespace cm::supervise;
using namespace std::chrono_literals;
using cm::link::ProcessKind;

namespace
{

namespace fs = std::filesystem;

// A directory of the test's own, removed with this object (cm/test/TempDir.h).
struct Dir : cm::test::TempDir
{
    Dir() : cm::test::TempDir{"cm_runtime_test"} {}
};

cm::link::Fingerprint fingerprint(const fs::path& data, CentreKey key)
{
    auto const loaded = load_key(key_path(data, key), false);
    BOOST_REQUIRE(loaded);
    return loaded->key.fingerprint();
}

// The block the supervisor would write for `kind`, its supervisor on a port nobody listens on.
LaunchInfo block_for(const fs::path& data, ProcessKind kind)
{
    for (auto const key : {CentreKey::centre, CentreKey::login, CentreKey::store, CentreKey::social, CentreKey::web, CentreKey::relay, CentreKey::map})
        BOOST_REQUIRE(load_key(key_path(data, key), true));
    LaunchInfo info;
    info.process_id = static_cast<std::uint64_t>(kind) + 1;
    info.profile = std::string{cm::link::to_string(kind)};
    auto token = cm::link::new_token();
    BOOST_REQUIRE(token);
    auto supervisor = cm::link::KeyPair::generate();
    BOOST_REQUIRE(supervisor);
    info.identities.push_back({kind, cm::link::Invitation{"127.0.0.1", 9, *token, supervisor->fingerprint()}});
    info.login = Address{"127.0.0.1", 41001};
    info.store = Address{"127.0.0.1", 41002};
    info.social = Address{"127.0.0.1", 41003};
    info.centre_key = fingerprint(data, CentreKey::centre);
    info.extra.emplace_back("login_key", fingerprint(data, CentreKey::login).to_string());
    info.extra.emplace_back("store_key", fingerprint(data, CentreKey::store).to_string());
    info.extra.emplace_back("social_key", fingerprint(data, CentreKey::social).to_string());
    info.extra.emplace_back("web_key", fingerprint(data, CentreKey::web).to_string());
    info.extra.emplace_back("relay_key", fingerprint(data, CentreKey::relay).to_string());
    info.extra.emplace_back("map_key", fingerprint(data, CentreKey::map).to_string());
    return info;
}

ServiceRuntime::Options options_for(const fs::path& data, ProcessKind kind, std::optional<LaunchInfo> block)
{
    ServiceRuntime::Options options;
    options.kind = kind;
    options.data_dir = data;
    options.handle_signals = false;
    if (block)
    {
        options.supervised = true;
        auto text = block->to_string();
        BOOST_REQUIRE(text);
        options.launch_block = *text;
    }
    return options;
}

} // namespace

BOOST_AUTO_TEST_SUITE(centre_keys)

BOOST_AUTO_TEST_CASE(made_once_private_and_never_replaced)
{
    Dir dir;
    BOOST_TEST(make_keys_dir(dir.path()).has_value());
    auto const file = key_path(dir.path(), CentreKey::centre);
    BOOST_TEST(file.filename() == "centre.key");
    BOOST_TEST(!load_key(file, false).has_value()); // missing, not made
    auto const made = load_key(file, true);
    BOOST_TEST_REQUIRE(made.has_value());
    BOOST_TEST(made->created);
    BOOST_TEST(!cm::paths::open_to_others(file));
    auto const again = load_key(file, true);
    BOOST_TEST_REQUIRE(again.has_value());
    BOOST_TEST(!again->created);
    BOOST_TEST(again->key.fingerprint().to_string() == made->key.fingerprint().to_string());
    // Open to others: refused, left as it is.
#ifndef _WIN32
    fs::permissions(file, fs::perms::group_read, fs::perm_options::add);
    BOOST_TEST(!load_key(file, true).has_value());
#endif
    // Not a key: refused, left as it is.
    auto const other = key_path(dir.path(), CentreKey::login);
    BOOST_TEST(cm::paths::write_private(other, "not a key\n").has_value());
    BOOST_TEST(!load_key(other, true).has_value());
    BOOST_TEST(fs::exists(other));
}

BOOST_AUTO_TEST_CASE(two_makers_keep_one_key)
{
    Dir dir;
    BOOST_TEST_REQUIRE(make_keys_dir(dir.path()).has_value());
    auto const file = key_path(dir.path(), CentreKey::store);
    std::array<std::string, 8> seen;
    std::vector<std::thread> threads;
    for (std::size_t i = 0; i < seen.size(); ++i)
        threads.emplace_back([&, i] {
            if (auto const key = load_key(file, true))
                seen[i] = key->key.fingerprint().to_string();
        });
    for (auto& thread : threads)
        thread.join();
    for (auto const& one : seen)
        BOOST_TEST(one == fingerprint(dir.path(), CentreKey::store).to_string());
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(service_runtime)

BOOST_AUTO_TEST_CASE(alone_it_makes_its_keys_and_reads_the_others)
{
    Dir dir;
    BOOST_TEST_REQUIRE(make_keys_dir(dir.path()).has_value());
    BOOST_TEST_REQUIRE(load_key(key_path(dir.path(), CentreKey::login), true).has_value());
    auto runtime = ServiceRuntime::open(options_for(dir.path(), ProcessKind::store, std::nullopt));
    BOOST_TEST_REQUIRE(runtime.has_value(), (runtime ? "" : runtime.error()));
    auto& rt = **runtime;
    BOOST_TEST(!rt.supervised());
    BOOST_TEST(!rt.own_port().has_value());
    BOOST_TEST(fs::exists(key_path(dir.path(), CentreKey::centre)));
    BOOST_TEST(fs::exists(key_path(dir.path(), CentreKey::store)));
    BOOST_TEST(rt.keys().server.fingerprint().to_string() == fingerprint(dir.path(), CentreKey::centre).to_string());
    BOOST_TEST(rt.keys().client.fingerprint().to_string() == fingerprint(dir.path(), CentreKey::store).to_string());
    BOOST_TEST(rt.keys().peer(ProcessKind::login).has_value());
    BOOST_TEST(!rt.keys().peer(ProcessKind::social).has_value()); // no social.key here
    BOOST_TEST(rt.keys().notes.size() == 2U);                    // centre.key and store.key made
    BOOST_TEST(rt.directory().social.port == default_social_port);
    BOOST_TEST(rt.directory().centre_key.to_string() == rt.keys().server.fingerprint().to_string());
    BOOST_TEST(!rt.connected());
    // Alone: the default storage, in the data directory.
    BOOST_TEST(std::get<fs::path>(rt.storage().database) == dir.path() / "store.db");
    BOOST_TEST(rt.storage().log_dir == dir.path() / "logs");

    // Its own stop.
    BOOST_TEST(!rt.stop_requested().has_value());
    rt.ready();
    std::thread later{[&] {
        std::this_thread::sleep_for(50ms);
        rt.request_stop(2s);
    }};
    auto const stop = rt.wait();
    later.join();
    BOOST_TEST(static_cast<int>(stop.source) == static_cast<int>(ServiceRuntime::Stop::Source::program));
    BOOST_TEST(stop.grace.count() == 2000);
    BOOST_TEST(static_cast<int>(rt.state()) == static_cast<int>(cm::link::ProcessState::stopping));
    rt.request_stop(1s); // a second request only shortens the grace
    BOOST_TEST(rt.stop_requested()->grace.count() == 1000);
}

BOOST_AUTO_TEST_CASE(supervised_it_takes_the_block)
{
    Dir dir;
    BOOST_TEST_REQUIRE(make_keys_dir(dir.path()).has_value());
    auto const block = block_for(dir.path(), ProcessKind::social);
    auto runtime = ServiceRuntime::open(options_for(dir.path(), ProcessKind::social, block));
    BOOST_TEST_REQUIRE(runtime.has_value(), (runtime ? "" : runtime.error()));
    auto& rt = **runtime;
    BOOST_TEST(rt.supervised());
    BOOST_TEST(rt.own_port().value_or(0) == 41003);
    BOOST_TEST(rt.directory().login.port == 41001);
    BOOST_TEST(rt.keys().peer(ProcessKind::login)->to_string() ==
               fingerprint(dir.path(), CentreKey::login).to_string());
    BOOST_TEST(rt.keys().peer(ProcessKind::store)->to_string() ==
               fingerprint(dir.path(), CentreKey::store).to_string());
    BOOST_TEST(!rt.keys().peer(ProcessKind::social).has_value()); // its own is keys().client
    BOOST_TEST(rt.keys().notes.empty());
    BOOST_TEST(rt.launch_info()->process_id == 3U);
    // No storage lines: the defaults.
    BOOST_TEST(std::get<fs::path>(rt.storage().database) == dir.path() / "social.db");
    BOOST_TEST(rt.storage().log_dir == dir.path() / "logs");
}

BOOST_AUTO_TEST_CASE(supervised_it_takes_its_storage_from_the_block)
{
    Dir dir;
    BOOST_TEST_REQUIRE(make_keys_dir(dir.path()).has_value());
    auto const given = [&](Storage const& storage) {
        auto block = block_for(dir.path(), ProcessKind::store);
        for (auto& line : storage_lines(storage, dir.path()))
            block.extra.push_back(std::move(line));
        auto runtime = ServiceRuntime::open(options_for(dir.path(), ProcessKind::store, block));
        BOOST_TEST_REQUIRE(runtime.has_value(), (runtime ? "" : runtime.error()));
        return (*runtime)->storage();
    };
    // Any path travels: spaces, '%', letters that are not ASCII; a relative one is read from the data directory.
    auto const file = dir.path() / fs::path{u8"disque 2"} / fs::path{u8"cm%store été.db"};
    auto storage = given({.database = file, .log_dir = "../journaux"});
    BOOST_TEST(std::get<fs::path>(storage.database) == file);
    BOOST_TEST(storage.log_dir == dir.path().parent_path() / "journaux");
    storage = given({.database = fs::path{"sub/other.db"}, .log_dir = "logs"});
    BOOST_TEST(std::get<fs::path>(storage.database) == (dir.path() / "sub" / "other.db").lexically_normal());

    // A server, with any password.
    for (auto const engine : {cm::store::Engine::mysql, cm::store::Engine::postgresql})
    {
        cm::store::ServerOptions server;
        server.engine = engine;
        server.host = "db.example";
        server.port = 3307;
        server.user = "cm user";
        server.password = "p@ss:w/rd% #\xc3\xa9";
        server.database = "store";
        storage = given({.database = server, .log_dir = "logs"});
        BOOST_REQUIRE(std::holds_alternative<cm::store::ServerOptions>(storage.database));
        auto const& back = std::get<cm::store::ServerOptions>(storage.database);
        BOOST_TEST((back.engine == engine));
        BOOST_TEST(back.host == server.host);
        BOOST_TEST(back.port == server.port);
        BOOST_TEST(back.user == server.user);
        BOOST_TEST(back.password == server.password);
        BOOST_TEST(back.database == server.database);
    }

    // An address that is not one, a line that does not decode: it does not start, and the password is not told.
    auto unknown = block_for(dir.path(), ProcessKind::store);
    unknown.extra.emplace_back("database", "oracle://me:secret@host/store");
    auto const refused = ServiceRuntime::open(options_for(dir.path(), ProcessKind::store, unknown));
    BOOST_REQUIRE(!refused.has_value());
    BOOST_TEST(!refused.error().contains("secret"), refused.error());
    auto broken = block_for(dir.path(), ProcessKind::store);
    broken.extra.emplace_back("database", "/a%2");
    BOOST_TEST(!ServiceRuntime::open(options_for(dir.path(), ProcessKind::store, broken)).has_value());
}

BOOST_AUTO_TEST_CASE(supervised_it_refuses_what_does_not_match)
{
    Dir dir;
    BOOST_TEST_REQUIRE(make_keys_dir(dir.path()).has_value());
    auto const good = block_for(dir.path(), ProcessKind::store);

    auto other_key = cm::link::KeyPair::generate();
    BOOST_REQUIRE(other_key);
    auto wrong_centre = good;
    wrong_centre.centre_key = other_key->fingerprint();
    BOOST_TEST(!ServiceRuntime::open(options_for(dir.path(), ProcessKind::store, wrong_centre)).has_value());

    auto wrong_own = good;
    wrong_own.extra[1].second = other_key->fingerprint().to_string(); // store_key
    BOOST_TEST(!ServiceRuntime::open(options_for(dir.path(), ProcessKind::store, wrong_own)).has_value());

    auto missing = good;
    missing.extra.pop_back(); // no map_key
    BOOST_TEST(!ServiceRuntime::open(options_for(dir.path(), ProcessKind::store, missing)).has_value());

    // A block for the store given to the login service.
    BOOST_TEST(!ServiceRuntime::open(options_for(dir.path(), ProcessKind::login, good)).has_value());

    // Supervised, a missing key file is not made (the supervisor makes them).
    fs::remove(key_path(dir.path(), CentreKey::store));
    BOOST_TEST(!ServiceRuntime::open(options_for(dir.path(), ProcessKind::store, good)).has_value());
    BOOST_TEST(!fs::exists(key_path(dir.path(), CentreKey::store)));
}

// What is asked of a server is not lost between the supervisor and its services.
BOOST_AUTO_TEST_CASE(the_address_of_a_database_comes_back_whole)
{
    fs::path const dir{"data"};
    for (std::string const text : {"mysql://me:p%40ss@db.lan:3307/a", "postgresql://me:x@db.lan:5432/a?tls=verify", "mysql://me:x@db.lan:3306/a?ca=%2Fetc%2Fmy%20ca.pem"})
        BOOST_TEST(to_text(parse_place(text, dir).value()) == text);
    BOOST_TEST(!parse_place("mysql://me:x@db.lan/a?tls=maybe", dir).has_value());
}

BOOST_AUTO_TEST_SUITE_END()
