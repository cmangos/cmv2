// SPDX-License-Identifier: MIT
// The game's database of a test: a file, or one of the server of CM_TEST_ENGINE ("mysql", "postgresql").
#pragma once

#include <boost/test/unit_test.hpp>

#include "vault/db/Characters.h"
#include "vault/db/Database.h"

#include <cm/test/Server.h>
#include <cm/test/TempDir.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace cm::vault::test
{

using Why = Refusal::Why;

inline constexpr std::int64_t now = 1'800'000'000;

inline store::Engine engine()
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

// Three realms of three games, and nobody yet.
struct Game
{
    cm::test::TempDir dir{"cm_vault_db"};
    std::unique_ptr<cm::test::PreparedDatabase> server;
    store::Place place = dir / "store.db";
    std::unique_ptr<store::Database> db;
    CreationRules rules;
    News news;

    Game()
    {
        if (engine() != store::Engine::sqlite)
        {
            server = std::make_unique<cm::test::PreparedDatabase>(engine(), "store", [](store::ServerOptions const& where) { return open_database(where, "test", now).has_value(); });
            place = server->options();
        }
        open();
        for (auto const& [realm, expansion] : {std::pair{1, link::Expansion::classic}, {2, link::Expansion::tbc}, {3, link::Expansion::wotlk}})
            BOOST_REQUIRE(put_realm(*db, {realm, expansion, {}}).value_or(false));
    }
    void open()
    {
        db.reset();
        auto opened = open_database(place, "test", now);
        BOOST_REQUIRE_MESSAGE(opened, (opened ? std::string{} : store::describe(opened.error())));
        db = std::make_unique<store::Database>(std::move(opened->db));
        // What these tests look at does not depend on it, and a busy disk makes each write wait: 100 s of it, and one of work.
        if (engine() == store::Engine::sqlite)
            BOOST_REQUIRE(db->execute_script("PRAGMA synchronous = OFF").has_value());
    }

    static Character wanted(std::string name, std::int64_t realm = 3, std::int64_t account = 7)
    {
        Character out;
        out.realm = realm;
        out.account = account;
        out.name = std::move(name);
        out.looks = {1, 2, 1, 3, 4, 5, 6, 7};
        out.place = {{571, 1.5, -2.25, 300.125, 3.0}, 4395, 12, Point{530, 9.5, 8.5, 7.5, 0.5}};
        out.level = 12;
        out.money = 5'000'000'000; // above 32 bits
        out.health = 480;
        return out;
    }
    Character make(std::string name, std::int64_t realm = 3, std::int64_t account = 7)
    {
        auto made = create_character(*db, wanted(std::move(name), realm, account), rules, now);
        BOOST_REQUIRE_MESSAGE(made, "refused: " << (made ? 0 : static_cast<int>(made.error().why)));
        return *made;
    }
    Why why_not(std::string name, std::int64_t realm = 3, std::int64_t account = 7)
    {
        auto const made = create_character(*db, wanted(std::move(name), realm, account), rules, now);
        BOOST_REQUIRE(!made);
        return made.error().why;
    }
    std::int64_t count(std::string_view table)
    {
        return db->scalar_int64("SELECT count(*) FROM " + std::string{table})->value_or(-1);
    }
};

} // namespace cm::vault::test
