// SPDX-License-Identifier: MIT
// Realms whose data are in several databases, some of them away. With CM_TEST_MYSQL and CM_TEST_POSTGRESQL, of several engines at once.
#define BOOST_TEST_MODULE cm_vault_bases
#include <boost/test/included/unit_test.hpp>

#include "vault/db/Database.h"
#include "vault/server/Bases.h"

#include <cm/store/Vfs.h>
#include <cm/supervise/ServiceRuntime.h>
#include <cm/test/Server.h>
#include <cm/test/TempDir.h>

#include <chrono>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <variant>

using namespace cm;
using namespace cm::vault;
using namespace std::chrono_literals;
using link::Expansion;
namespace fs = std::filesystem;

namespace
{

constexpr std::int64_t now = 1'800'000'000;

struct Server
{
    cm::test::TempDir dir{"cm_vault_bases"};
    std::mutex mutex;
    std::string lines; // written by the log's thread
    log::Log log;
    boost::asio::io_context control;
    std::unique_ptr<Bases> bases;

    Server()
    {
        log.add_function({.level = log::Level::debug, .call = [this](log::Level, std::string_view line) {
                               std::lock_guard const lock{mutex};
                               lines += line;
                           }});
        start();
    }
    ~Server() { bases.reset(); }
    Server(Server const&) = delete;
    Server& operator=(Server const&) = delete;

    void start()
    {
        bases.reset();
        BasesOptions options;
        options.data_dir = dir.path();
        options.now = [] { return now; };
        options.retry = 100ms;
        options.writer.retry_interval = 50ms;
        auto opened = Bases::open(dir / "store.db", control, log, options);
        BOOST_REQUIRE_MESSAGE(opened, (opened ? std::string{} : store::describe(opened.error())));
        bases = std::move(*opened);
    }
    bool said(std::string_view words)
    {
        std::lock_guard const lock{mutex};
        return lines.contains(words);
    }
    bool until(std::function<bool()> const& condition, std::chrono::milliseconds limit = 20s)
    {
        auto const end = std::chrono::steady_clock::now() + limit;
        while (!condition())
        {
            if (std::chrono::steady_clock::now() >= end)
                return false;
            control.restart();
            control.run_one_for(20ms);
        }
        return true;
    }
    // Empty: done; else why not.
    std::string place(std::int64_t realm, std::string where, Expansion expansion = Expansion::wotlk)
    {
        std::optional<std::string> answer;
        bases->place_realm(realm, expansion, std::move(where),
            [&](cm::expected<void, std::string> const& result) { answer = result ? std::string{} : result.error(); });
        BOOST_REQUIRE(until([&] { return answer.has_value(); }));
        return *answer;
    }
    // The error of a write, or nothing; its character's id in `last`.
    std::string make(std::int64_t realm, std::string const& name)
    {
        Character wanted;
        wanted.realm = realm;
        wanted.account = 7;
        wanted.name = name;
        std::optional<std::string> answer;
        auto const id = std::make_shared<std::int64_t>(0);
        bases->change(realm,
            [wanted, id](store::Database& db) -> Bases::Status {
                auto const made = create_character(db, wanted, {}, now);
                if (!made)
                    return cm::unexpected(store::Error{store::ErrorKind::constraint, static_cast<int>(made.error().why), "refused"});
                *id = made->id;
                return {};
            },
            [&](Bases::Status const& status) { answer = status ? std::string{} : store::describe(status.error()); });
        BOOST_REQUIRE(until([&] { return answer.has_value(); }));
        last = *id;
        return *answer;
    }
    std::string names(std::int64_t realm)
    {
        auto const out = std::make_shared<std::string>();
        std::optional<bool> answer;
        bases->look(realm,
            [realm, out](store::Database& db) -> Bases::Status {
                auto const found = search_characters(db, realm, "", {}, false, 100);
                if (!found)
                    return cm::unexpected(found.error());
                for (auto const& one : *found)
                    *out += one.name + " ";
                return {};
            },
            [&](Bases::Status const& status) { answer = status.has_value(); });
        BOOST_REQUIRE(until([&] { return answer.has_value(); }));
        return *answer ? *out : "refused";
    }
    [[nodiscard]] RealmState state(std::int64_t realm) const
    {
        for (auto const& one : bases->realms())
            if (one.realm == realm)
                return one;
        BOOST_FAIL("no such realm");
        return {};
    }
    bool ready(std::int64_t realm)
    {
        return until([&] { return !state(realm).why_not.has_value(); });
    }

    std::int64_t last = 0;
};

} // namespace

BOOST_FIXTURE_TEST_SUITE(bases, Server)

BOOST_AUTO_TEST_CASE(each_realm_where_it_was_put)
{
    BOOST_TEST(place(1, "") == "");
    BOOST_TEST(place(2, "") == "");
    BOOST_TEST(!fs::exists(dir / "test.db"));
    BOOST_TEST(place(3, "test.db", Expansion::tbc) == "");
    BOOST_TEST(place(4, "test.db", Expansion::classic) == ""); // two in the same one
    BOOST_TEST(make(1, "Maria") == "");
    BOOST_TEST(make(2, "Bea") == "");
    BOOST_TEST(make(3, "Thrall") == "");
    BOOST_TEST(make(4, "Jaina") == "");
    BOOST_TEST(names(1) == "Maria ");
    BOOST_TEST(names(2) == "Bea ");
    BOOST_TEST(names(3) == "Thrall ");
    BOOST_TEST(names(4) == "Jaina ");

    // After a restart, the same, and really in those files.
    start();
    BOOST_TEST(bases->realms().size() == 4U);
    BOOST_REQUIRE((ready(3) && ready(4)));
    BOOST_TEST(names(1) == "Maria ");
    BOOST_TEST(names(3) == "Thrall ");
    BOOST_TEST(state(1).place == "");
    BOOST_TEST(state(3).place.contains("test.db"));
    BOOST_TEST((state(3).expansion == Expansion::tbc));
    bases.reset();
    auto alone = store::Database::open(dir / "test.db");
    BOOST_REQUIRE(alone.has_value());
    BOOST_TEST(search_characters(*alone, 3, "", {}, false, 9)->size() == 1U);
    BOOST_TEST(search_characters(*alone, 1, "", {}, false, 9)->empty());
}

BOOST_AUTO_TEST_CASE(of_any_engine_at_once)
{
    std::map<std::int64_t, std::unique_ptr<cm::test::ServerDatabase>> servers;
    BOOST_TEST(place(1, "") == "");
    BOOST_TEST(place(2, "beside.db") == "");
    std::int64_t realm = 3;
    for (auto const engine : {store::Engine::mysql, store::Engine::postgresql})
    {
        if (cm::test::server_url(engine).empty())
            continue;
        servers.emplace(realm, std::make_unique<cm::test::ServerDatabase>(engine));
        BOOST_TEST(place(realm, supervise::to_text(servers.at(realm)->options())) == "");
        ++realm;
    }
    for (std::int64_t i = 1; i < realm; ++i)
        BOOST_TEST(make(i, "Maria") == "");
    start();
    for (std::int64_t i = 1; i < realm; ++i)
    {
        BOOST_REQUIRE(ready(i));
        BOOST_TEST(names(i) == "Maria ", i);
    }
    // Its password is told to nobody.
    for (auto const& [id, server] : servers)
    {
        store::Place const whole = server->options();
        auto const& password = std::get<store::ServerOptions>(whole).password;
        BOOST_REQUIRE(!password.empty());
        BOOST_TEST(!state(id).place.contains(password));
        BOOST_TEST(!said(password));
    }
    bases.reset(); // before their databases go
}

BOOST_AUTO_TEST_CASE(one_that_is_away_holds_back_its_realms_only)
{
    BOOST_TEST(place(1, "") == "");
    BOOST_TEST(place(2, "away.db") == "");
    BOOST_TEST(make(2, "Bea") == "");
    bases.reset();
    for (auto const* end : {"", "-wal", "-shm"})
        if (fs::exists(dir / (std::string{"away.db"} + end)))
            fs::rename(dir / (std::string{"away.db"} + end), dir / (std::string{"kept.db"} + end));
    std::ofstream{dir / "away.db"} << "this is no database, and it is long enough to be read as one by whoever tries";

    start();
    BOOST_TEST(make(1, "Maria") == "");
    BOOST_REQUIRE(until([&] { return said("cannot be used, its realms wait"); }));
    BOOST_TEST(state(2).why_not.has_value());
    BOOST_TEST(make(2, "Zed").contains("the database of realm 2"));
    BOOST_TEST(names(2) == "refused");
    BOOST_TEST(names(1) == "Maria ");

    // Back: found by itself, with what it had.
    fs::remove(dir / "away.db");
    fs::rename(dir / "kept.db", dir / "away.db");
    BOOST_REQUIRE(ready(2));
    BOOST_TEST(names(2) == "Bea ");
}

BOOST_AUTO_TEST_CASE(a_place_that_cannot_be_is_refused_and_nothing_is_kept)
{
    BOOST_TEST(place(1, "mysql://").size() > 0U);
    BOOST_TEST(place(1, "mysql://nobody:hush@127.0.0.1:1/none").size() > 0U);
    BOOST_TEST(!said("hush"));
    std::ofstream{dir / "text.db"} << "this is no database, and it is long enough to be read as one by whoever tries";
    BOOST_TEST(place(1, "text.db").size() > 0U);
    BOOST_TEST(!bases->knows(1));
    BOOST_TEST(make(1, "Maria").contains("no realm 1"));
    start();
    BOOST_TEST(bases->realms().empty());
    BOOST_TEST(place(1, "good.db") == ""); // then right
}

BOOST_AUTO_TEST_CASE(the_data_of_another_realm_are_never_mixed)
{
    BOOST_TEST(place(1, "one.db") == "");
    BOOST_TEST(place(1, "one.db") == "");                    // the same again: nobody is there yet
    BOOST_TEST(make(1, "Maria") == "");
    BOOST_TEST(place(1, "one.db").contains("another number")); // a new realm of this number would take her
    BOOST_TEST(place(1, "").contains("already"));            // elsewhere: not like that
    BOOST_TEST(place(1, "two.db").contains("already"));
    BOOST_TEST(place(1, "one.db", Expansion::tbc).size() > 0U); // another game, with characters
    BOOST_TEST((state(1).expansion == Expansion::wotlk));

    // The file of another server, where a realm 2 has characters: open already, or not.
    {
        auto other = open_database(dir / "other.db", "test", now);
        BOOST_REQUIRE(put_realm(other->db, {2, Expansion::wotlk, {}}).value());
        Character theirs;
        theirs.realm = 2;
        theirs.account = 1;
        theirs.name = "Theirs";
        BOOST_REQUIRE(create_character(other->db, theirs, {}, now).has_value());
    }
    BOOST_TEST(place(2, "other.db").contains("another number"));
    BOOST_TEST(place(3, "other.db") == ""); // a realm it does not have
    BOOST_TEST(place(2, "other.db").contains("another number"));
    BOOST_TEST(!bases->knows(2));
}

BOOST_AUTO_TEST_CASE(the_game_of_a_realm_changes_while_nobody_is_there)
{
    auto const change = [&](std::int64_t realm, Expansion expansion) {
        std::optional<std::string> answer;
        bases->change_game(realm, expansion, [&](cm::expected<void, std::string> const& result) { answer = result ? std::string{} : result.error(); });
        BOOST_REQUIRE(until([&] { return answer.has_value(); }));
        return *answer;
    };
    for (auto const* where : {"", "one.db"})
    {
        std::int64_t const realm = std::string_view{where}.empty() ? 1 : 2;
        BOOST_TEST(place(realm, where) == "");
        BOOST_TEST(change(realm, Expansion::tbc) == "");
        BOOST_TEST((state(realm).expansion == Expansion::tbc));
        BOOST_TEST(make(realm, "Maria") == "");
        BOOST_TEST(change(realm, Expansion::tbc) == "");
        BOOST_TEST(change(realm, Expansion::wotlk).contains("cannot change"));
        BOOST_TEST((state(realm).expansion == Expansion::tbc));
    }
    BOOST_TEST(change(7, Expansion::tbc).contains("no realm 7"));
    start(); // it is written, in the common one and in its own
    BOOST_REQUIRE(ready(2));
    BOOST_TEST((state(1).expansion == Expansion::tbc));
    BOOST_TEST((state(2).expansion == Expansion::tbc));
    BOOST_TEST(names(2) == "Maria ");
}

BOOST_AUTO_TEST_CASE(a_slow_one_slows_nobody_else)
{
    BOOST_TEST(place(1, "") == "");
    BOOST_TEST(place(2, "slow/slow.db").size() > 0U); // no such folder
    fs::create_directories(dir / "slow");
    BOOST_TEST(place(2, "slow/slow.db") == "");
    store::vfs::set_faults({.sync_delay = 1500ms}, dir / "slow");
    bool slow_done = false;
    bases->change(2, [](store::Database& db) -> Bases::Status { return put_realm(db, {9, Expansion::tbc, {}}).transform([](bool) {}); },
        [&](Bases::Status const&) { slow_done = true; });
    auto const begin = std::chrono::steady_clock::now();
    for (auto const* name : {"Aa", "Bb", "Cc"})
        BOOST_TEST(make(1, name) == "");
    BOOST_TEST((std::chrono::steady_clock::now() - begin < 1200ms));
    BOOST_TEST(!slow_done);
    // A read there waits for the write asked before it, and sees it.
    std::int64_t seen = -1;
    auto const count = std::make_shared<std::int64_t>(-1);
    bases->look(2,
        [count](store::Database& db) -> Bases::Status {
            *count = db.scalar_int64("SELECT count(*) FROM realm WHERE realm_id = 9")->value_or(-1);
            return {};
        },
        [&](Bases::Status const&) { seen = *count; });
    BOOST_TEST(until([&] { return seen >= 0; }));
    BOOST_TEST(seen == 1);
    BOOST_TEST(until([&] { return slow_done; }));
    store::vfs::clear_faults();
}

BOOST_AUTO_TEST_SUITE_END()
