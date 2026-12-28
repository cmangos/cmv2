// SPDX-License-Identifier: MIT
// The game's database and its characters, on SQLite or on the server of CM_TEST_ENGINE ("mysql", "postgresql").
#define BOOST_TEST_MODULE cm_vault_db
#include <boost/test/included/unit_test.hpp>

#include "vault/db/Characters.h"
#include "vault/db/Database.h"

#include <cm/test/Server.h>
#include <cm/test/TempDir.h>

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

using namespace cm;
using namespace cm::vault;
using Why = Refusal::Why;

namespace
{

constexpr std::int64_t now = 1'800'000'000;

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

// Three realms of three games, and nobody yet.
struct Game
{
    cm::test::TempDir dir{"cm_vault_db"};
    std::unique_ptr<cm::test::ServerDatabase> server;
    store::Place place = dir / "store.db";
    std::unique_ptr<store::Database> db;
    CreationRules rules;

    Game()
    {
        if (engine() != store::Engine::sqlite)
        {
            server = std::make_unique<cm::test::ServerDatabase>(engine());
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

} // namespace

BOOST_FIXTURE_TEST_SUITE(characters, Game)

BOOST_AUTO_TEST_CASE(what_was_written_is_read_after_a_restart)
{
    auto const made = make("mARIA");
    BOOST_TEST(made.name == "Maria");
    BOOST_TEST(made.created_at == now);
    open();
    auto const read = find_character(*db, 3, made.id);
    BOOST_REQUIRE(read.has_value());
    auto const asked = wanted("Maria");
    BOOST_TEST((read->looks == asked.looks));
    BOOST_TEST((read->place.at == asked.place.at));
    BOOST_TEST((read->place.comes_back == asked.place.comes_back));
    BOOST_TEST(read->place.instance.value_or(0) == 12);
    BOOST_TEST(read->place.zone == 4395);
    BOOST_TEST(read->account == 7);
    BOOST_TEST(read->level == 12);
    BOOST_TEST(read->money == 5'000'000'000);
    BOOST_TEST(read->health == 480);
    BOOST_TEST(!read->deleted_at.has_value());
    BOOST_TEST(find_character(*db, 3, "MARIA")->id == made.id);

    // Nowhere special to come back to: none is read.
    auto plain = wanted("Simple");
    plain.place.comes_back.reset();
    plain.place.instance.reset();
    auto const simple = create_character(*db, plain, rules, now);
    BOOST_REQUIRE(simple.has_value());
    BOOST_TEST(!simple->place.comes_back.has_value());
    BOOST_TEST(!simple->place.instance.has_value());
}

BOOST_AUTO_TEST_CASE(a_character_is_of_one_realm)
{
    auto const here = make("Maria", 3);
    auto const there = make("Maria", 2); // the same name, elsewhere
    BOOST_TEST(here.id != there.id);
    BOOST_TEST((find_character(*db, 2, here.id).error().why == Why::not_found));
    BOOST_TEST(find_character(*db, 2, "maria")->id == there.id);
    BOOST_TEST((rename_character(*db, 2, here.id, "Other", {}).error().why == Why::not_found));
    BOOST_TEST((delete_character(*db, 2, here.id, now).error().why == Why::not_found));
    BOOST_TEST((restore_character(*db, 2, here.id, rules).error().why == Why::not_found));
    BOOST_TEST(find_character(*db, 3, here.id)->name == "Maria");
    BOOST_TEST((why_not("Lost", 9) == Why::no_such_realm));

    make("Second", 3);
    make("Else", 3, 8);
    auto const list = characters_of(*db, 3, 7);
    BOOST_REQUIRE(list->size() == 2U);
    BOOST_TEST(list->front().name == "Maria");
    BOOST_TEST(list->back().name == "Second");
    using Counts = std::vector<std::pair<std::int64_t, std::int64_t>>;
    BOOST_TEST((character_counts(*db, 7).value() == Counts{{2, 1}, {3, 2}}));
    BOOST_TEST(character_counts(*db, 99)->empty());
}

BOOST_AUTO_TEST_CASE(names_taken_reserved_or_wrong)
{
    make("Maria");
    BOOST_TEST((why_not("MARIA", 3, 8) == Why::name_taken));
    auto const wrong = create_character(*db, wanted("Ma ria"), rules, now);
    BOOST_TEST((wrong.error().why == Why::name_invalid));
    BOOST_TEST((wrong.error().problem == link::msg::NameProblem::invalid_character));

    BOOST_TEST(reserve_name(*db, 3, "Arthas", now).value());
    BOOST_TEST(!reserve_name(*db, 3, "ARTHAS", now).value());
    BOOST_TEST((reserve_name(*db, 3, "a b", now).error().why == Why::name_invalid));
    BOOST_TEST((why_not("arthas") == Why::name_reserved));
    make("Arthas", 2); // that realm did not
    BOOST_TEST(release_name(*db, 3, "aRTHAS").value());
    BOOST_TEST(!release_name(*db, 3, "Arthas").value());
    make("Arthas");
    // Refused: nothing is left of it.
    BOOST_TEST(count("character_identity") == 3);
    BOOST_TEST(count("character_name") == 3);
    BOOST_TEST(count("character_place") == 3);
    BOOST_TEST(count("character_progress") == 3);
}

BOOST_AUTO_TEST_CASE(a_new_name)
{
    auto const maria = make("Maria");
    make("Bea");
    BOOST_TEST((rename_character(*db, 3, maria.id, "bea", {}).error().why == Why::name_taken));
    BOOST_TEST((rename_character(*db, 3, maria.id, "B2", {}).error().why == Why::name_invalid));
    BOOST_TEST(rename_character(*db, 3, maria.id, "MARIA", {}).value() == "Maria"); // her own
    BOOST_TEST(rename_character(*db, 3, maria.id, "marie", {}).value() == "Marie");
    BOOST_TEST(find_character(*db, 3, "marie")->id == maria.id);
    BOOST_TEST(find_character(*db, 3, maria.id)->name == "Marie");
    BOOST_TEST((find_character(*db, 3, "maria").error().why == Why::not_found));
    make("Maria", 3, 8); // the old one is free
}

BOOST_AUTO_TEST_CASE(deleted_then_given_back)
{
    auto const maria = make("Maria");
    BOOST_REQUIRE(delete_character(*db, 3, maria.id, now + 5).has_value());
    BOOST_TEST((delete_character(*db, 3, maria.id, now + 6).error().why == Why::not_found));
    BOOST_TEST(characters_of(*db, 3, 7)->empty());
    BOOST_TEST((find_character(*db, 3, "Maria").error().why == Why::not_found));
    BOOST_TEST((rename_character(*db, 3, maria.id, "Marie", {}).error().why == Why::not_found));
    auto const gone = characters_of(*db, 3, 7, true);
    BOOST_REQUIRE(gone->size() == 1U);
    BOOST_TEST(gone->front().deleted_at.value_or(0) == now + 5);

    // Her name was taken meanwhile: another one, or nothing.
    auto const other = make("Maria", 3, 8);
    BOOST_TEST(other.id > maria.id);
    BOOST_TEST((restore_character(*db, 3, maria.id, rules).error().why == Why::name_taken));
    BOOST_TEST((restore_character(*db, 3, other.id, rules).error().why == Why::not_deleted));
    auto const back = restore_character(*db, 3, maria.id, rules, "Marie");
    BOOST_REQUIRE(back.has_value());
    BOOST_TEST(back->name == "Marie");
    BOOST_TEST(back->money == 5'000'000'000);
    BOOST_TEST(!back->deleted_at.has_value());
    BOOST_TEST(find_character(*db, 3, "marie")->id == maria.id);
}

BOOST_AUTO_TEST_CASE(only_so_many_for_an_account_on_a_realm)
{
    rules.per_realm = 2;
    auto const first = make("Aa");
    make("Bb");
    BOOST_TEST((why_not("Cc") == Why::too_many));
    make("Cc", 2);    // another realm
    make("Dd", 3, 8); // another account
    BOOST_REQUIRE(delete_character(*db, 3, first.id, now).has_value());
    make("Cc"); // a deleted one does not count
    BOOST_TEST((restore_character(*db, 3, first.id, rules).error().why == Why::too_many));
}

BOOST_AUTO_TEST_CASE(a_realm_with_characters_keeps_its_game)
{
    BOOST_TEST(put_realm(*db, {3, link::Expansion::tbc, {}}).value());
    make("Maria");
    BOOST_TEST(!put_realm(*db, {3, link::Expansion::wotlk, {}}).value());
    BOOST_TEST(put_realm(*db, {3, link::Expansion::tbc, {}}).value()); // the same: nothing to change
    BOOST_TEST(db->scalar_int64("SELECT expansion FROM realm WHERE realm_id = 3")->value_or(-1) == 1);
}

BOOST_AUTO_TEST_CASE(where_the_data_of_a_realm_are)
{
    BOOST_TEST(put_realm(*db, {9, link::Expansion::tbc, "elsewhere.db"}).value());
    auto const rows = realm_rows(*db);
    BOOST_REQUIRE(rows->size() == 4U);
    BOOST_TEST((rows->back() == RealmRow{9, link::Expansion::tbc, "elsewhere.db"}));
    BOOST_TEST(rows->front().place.empty());
    make("Maria");
    BOOST_TEST(has_characters(*db, 3).value());
    BOOST_TEST(!has_characters(*db, 2).value());
    BOOST_TEST(!put_realm(*db, {3, link::Expansion::wotlk, "elsewhere.db"}).value()); // her data would be left behind
}

BOOST_AUTO_TEST_CASE(searched_by_the_beginning_of_the_name)
{
    for (auto const* name : {"Maria", "Marc", "Zed", "Élodie"})
        make(name);
    make("Martin", 3, 8);
    make("Mara", 2);
    auto const gone = make("Marthe");
    BOOST_REQUIRE(delete_character(*db, 3, gone.id, now).has_value());
    auto const names = [&](std::string_view begins, std::optional<std::int64_t> account = {}, bool deleted = false, std::int64_t limit = 100) {
        std::string out;
        auto const found = search_characters(*db, 3, begins, account, deleted, limit);
        for (auto const& one : *found)
            out += one.name + " ";
        return out;
    };
    BOOST_TEST(names("MAR") == "Marc Maria Martin ");
    BOOST_TEST(names("mar", 7) == "Marc Maria ");
    BOOST_TEST(names("mar", {}, true) == "Marthe ");
    BOOST_TEST(names("mar", {}, false, 2) == "Marc Maria ");
    BOOST_TEST(names("él") == "Élodie "); // case beyond ASCII, on every engine
    BOOST_TEST(names("%").empty());
    BOOST_TEST(names("m_r").empty());
    BOOST_TEST(names("").size() == std::string_view{"Marc Maria Martin Zed Élodie "}.size());

    auto const zed = find_character(*db, 3, "Zed")->id;
    BOOST_REQUIRE(rename_character(*db, 3, zed, "Marx", {}).has_value());
    BOOST_TEST(names("marx") == "Marx ");
    BOOST_TEST(names("zed").empty());

    BOOST_REQUIRE(reserve_name(*db, 3, "Thrall", now).has_value());
    BOOST_REQUIRE(reserve_name(*db, 3, "Arthas", now).has_value());
    BOOST_TEST((reserved_names(*db, 3).value() == std::vector<std::string>{"arthas", "thrall"}));
    BOOST_TEST(reserved_names(*db, 2)->empty());
}

// Two of the same number cannot be, whatever was deleted.
BOOST_AUTO_TEST_CASE(a_number_is_never_given_twice)
{
    auto const last = make("Maria");
    BOOST_REQUIRE(db->exec("DELETE FROM character_identity WHERE character_id = ?", last.id).has_value());
    BOOST_TEST(count("character_name") == 0); // what refers to it went with it
    BOOST_TEST(count("character_place") == 0);
    BOOST_TEST(count("character_progress") == 0);
    open();
    BOOST_TEST(make("Bea").id > last.id);
}

BOOST_AUTO_TEST_SUITE_END()
