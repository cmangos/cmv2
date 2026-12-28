// SPDX-License-Identifier: MIT
// The accounts and the sessions of the page, on SQLite or on the server of CM_TEST_ENGINE ("mysql", "postgresql").
#define BOOST_TEST_MODULE cm_web_db
#include <boost/test/included/unit_test.hpp>

#include "web/db/Accounts.h"
#include "web/db/Database.h"

#include <cm/test/Server.h>
#include <cm/test/TempDir.h>

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

using namespace cm;
using namespace cm::web;

namespace
{

constexpr crypto::ScryptCost quick{.log_n = 4, .r = 8, .p = 1};

store::Engine engine()
{
    auto const* const given = std::getenv("CM_TEST_ENGINE");
    std::string const name = given != nullptr ? given : "sqlite";
    if (name == "sqlite")
        return store::Engine::sqlite;
    auto const found = name == "mysql" ? store::Engine::mysql : store::Engine::postgresql;
    if (cm::test::server_url(found).empty())
    {
        std::fputs("no server given for this engine: skipped\n", stderr);
        std::_Exit(77);
    }
    return found;
}

struct Base
{
    cm::test::TempDir dir{"cm_web_db"};
    std::unique_ptr<cm::test::ServerDatabase> server;
    store::Place place = dir / "web.db";
    std::unique_ptr<store::Database> db;
    crypto::SeededRandom random{5};

    Base()
    {
        if (engine() != store::Engine::sqlite)
        {
            server = std::make_unique<cm::test::ServerDatabase>(engine());
            place = server->options();
        }
        open();
    }
    void open()
    {
        db.reset();
        auto opened = open_database(place, "test", 100);
        BOOST_REQUIRE_MESSAGE(opened, (opened ? std::string{} : store::describe(opened.error())));
        db = std::make_unique<store::Database>(std::move(opened->db));
    }
    Password password(std::string_view text) { return make_password(text, random, quick).value(); }
    std::int64_t add(std::string name, bool is_default = false)
    {
        auto const id = add_account(*db,
            {.id = 0, .name = std::move(name), .password = password("long enough"), .has_default_password = is_default, .created_at = 100, .changed_at = 100});
        BOOST_REQUIRE(id.has_value());
        return *id;
    }
};

bool is(Refusal const& refusal, Refused why)
{
    auto const* const refused = std::get_if<Refused>(&refusal);
    return refused != nullptr && *refused == why;
}

} // namespace

BOOST_FIXTURE_TEST_SUITE(accounts, Base)

BOOST_AUTO_TEST_CASE(written_then_read_after_a_restart)
{
    auto const id = add("Admin", true);
    open();
    auto const read = read_accounts(*db);
    BOOST_REQUIRE(read.has_value());
    BOOST_TEST_REQUIRE(read->size() == 1U);
    auto const& one = read->front();
    BOOST_TEST(one.id == id);
    BOOST_TEST(one.name == "Admin");
    BOOST_TEST(one.has_default_password);
    BOOST_TEST(one.created_at == 100);
    BOOST_TEST((one.password.cost == quick));
    BOOST_TEST(matches(one.password, "long enough"));
    BOOST_TEST(!matches(one.password, "long enougH"));
    // The password is nowhere, and two that are the same do not look the same.
    BOOST_TEST((password("the same one") != password("the same one")));
}

BOOST_AUTO_TEST_CASE(a_name_is_taken_whatever_its_case)
{
    add("Admin");
    auto const again = add_account(*db, {.id = 0, .name = "aDMIN", .password = password("long enough"), .created_at = 1, .changed_at = 1});
    BOOST_REQUIRE(!again.has_value());
    BOOST_TEST(is(again.error(), Refused::taken));
    for (auto const* name : {"", "a b", "a\nb", "caf\xC3\xA9", "abcdefghijklmnopqrstuvwxyz1234567"})
        BOOST_TEST(!is_valid_name(name), name);
    BOOST_TEST(is_valid_name("A.b_c-9"));
}

BOOST_AUTO_TEST_CASE(a_new_password_ends_the_sessions)
{
    auto const id = add("one", true);
    auto const other = add("two");
    BOOST_REQUIRE(put_session(*db, {{1}, id, 100, 100}).has_value());
    BOOST_REQUIRE(put_session(*db, {{2}, other, 100, 100}).has_value());
    BOOST_REQUIRE(put_session(*db, {{2}, other, 100, 150}).has_value()); // used again
    BOOST_REQUIRE(set_password(*db, id, password("another one"), 200).has_value());
    auto const read = read_accounts(*db);
    BOOST_TEST(!read->front().has_default_password);
    BOOST_TEST(read->front().changed_at == 200);
    BOOST_TEST(matches(read->front().password, "another one"));
    auto const sessions = read_sessions(*db);
    BOOST_REQUIRE(sessions.has_value());
    BOOST_TEST_REQUIRE(sessions->size() == 1U);
    BOOST_TEST(sessions->front().account == other);
    BOOST_TEST(sessions->front().used_at == 150);
    BOOST_TEST(is(set_password(*db, 999, password("another one"), 200).error(), Refused::unknown));

    // Gone with its account.
    BOOST_REQUIRE(remove_account(*db, other).has_value());
    BOOST_TEST(read_sessions(*db)->empty());
    // And nobody comes in for an account that is no more.
    BOOST_TEST(!put_session(*db, {{3}, other, 100, 100}).has_value());
}

BOOST_AUTO_TEST_CASE(the_last_account_stays)
{
    auto const first = add("one");
    BOOST_TEST(is(remove_account(*db, first).error(), Refused::last_one));
    auto const second = add("two");
    BOOST_REQUIRE(remove_account(*db, first).has_value());
    BOOST_TEST(is(remove_account(*db, first).error(), Refused::unknown));
    BOOST_TEST(is(remove_account(*db, second).error(), Refused::last_one));
    BOOST_TEST(read_accounts(*db)->size() == 1U);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_CASE(which_passwords_are_taken)
{
    BOOST_TEST(password_problem("cmangos").has_value());
    BOOST_TEST(std::string{*password_problem("cmangos")}.contains("everybody"));
    BOOST_TEST(password_problem("1234567").has_value());
    BOOST_TEST(!password_problem("12345678").has_value());
    BOOST_TEST(!password_problem(std::string(128, 'x')).has_value());
    BOOST_TEST(password_problem(std::string(129, 'x')).has_value());
}
