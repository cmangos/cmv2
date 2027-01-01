// SPDX-License-Identifier: MIT
// The database of the login service: its tables and their constraints, the login secret, the settings, units of writes. On
// SQLite, or on the server of CM_TEST_ENGINE (TestData.h).
#define BOOST_TEST_MODULE cm_login_db
#include <boost/test/included/unit_test.hpp>

#include <cm/test/Parts.h>

#include "login/db/Database.h"
#include "login/db/Image.h"
#include "login/db/Settings.h"
#include "login/db/Trash.h"
#include "login/db/tests/TestData.h"

#include <cm/link/Limits.h>
#include <cm/store/Migrations.h>
#include <cm/store/Settings.h>
#include <cm/store/Writer.h>
#include <cm/test/TempDir.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <format>
#include <string>
#include <vector>

using namespace cm;
using namespace cm::login;
using namespace cm::login::test;

namespace
{

bool refused(cm::expected<int, store::Error> const& done)
{
    return !done.has_value() && done.error().kind == store::ErrorKind::constraint;
}

std::vector<std::uint8_t> bytes(std::size_t size, std::uint8_t value = 1)
{
    return std::vector<std::uint8_t>(size, value);
}

} // namespace

BOOST_AUTO_TEST_SUITE(schema)

BOOST_AUTO_TEST_CASE(a_new_database_gets_the_latest_schema)
{
    // A file, or a database of the server.
    cm::test::TempDir const dir{"cm_login_db"};
    std::unique_ptr<cm::test::ServerDatabase> server;
    store::Place place = dir / "login.db";
    if (test_engine() != store::Engine::sqlite)
    {
        server = std::make_unique<cm::test::ServerDatabase>(test_engine());
        place = server->options();
    }
    auto const latest = store::latest_version(db::schema());
    {
        auto opened = db::open_database(place, "test", data_epoch);
        if (!opened.has_value())
            BOOST_FAIL(store::describe(opened.error()));
        BOOST_TEST(opened->migration.from == 0u);
        BOOST_TEST(opened->migration.to == latest);
        BOOST_TEST(!opened->migration.backup.has_value());
        for (auto const* table : {"setting", "secret", "account", "account_ban", "ip_ban", "account_logon", "realm",
                 "realm_build", "rule", "rule_change", "experience", "start_place", "quest_experience", "quest_money", "spell_power", "weather", "flight_mount", "flight_junction", "ship", "explore_experience", "spell_companion", "form_look", "form_colour", "form_spell", "control_break", "class_avoidance", "body"})
            BOOST_TEST(opened->db.table_exists(table).value_or(false), table);
    }
    // Reopened: nothing to do.
    auto again = db::open_database(place, "test 2", data_epoch + 10);
    BOOST_REQUIRE(again.has_value());
    BOOST_TEST(again->migration.from == latest);
    BOOST_TEST(again->migration.to == latest);
    // One of a newer version: refused.
    BOOST_REQUIRE(again->db.exec("UPDATE schema_version SET version = ?", latest + 1).has_value());
    auto const newer = db::open_database(place, "test", data_epoch);
    BOOST_REQUIRE(!newer.has_value());
    BOOST_TEST(static_cast<int>(newer.error().kind) == static_cast<int>(store::ErrorKind::schema_too_new));
}

// Another program's database, given by mistake, is refused and left untouched.
// Version 1 said "up to an expansion"; version 2, which clients. Nothing else changes, and no id is given twice.
BOOST_AUTO_TEST_CASE(accounts_of_the_first_version_keep_what_they_may_do)
{
    TestDatabase place{false};
    auto& db = *place;
    auto first = db::schema();
    first.migrations.resize(1);
    BOOST_REQUIRE(store::migrate(db, first, {.binary_version = "test", .now = 1, .backup = false}).has_value());
    for (auto const& [name, expansion] : {std::pair{"OLD", 0}, {"BURNING", 1}, {"USUAL", 2}, {"GONE", 2}})
        BOOST_REQUIRE(db.exec("INSERT INTO account (username, salt, verifier, expansion, created_at) VALUES (?, ?, ?, ?, 7)", name,
                          bytes(32), bytes(32, 2), expansion).has_value());
    BOOST_REQUIRE(db::add_account_ban(db, 1, 5, std::nullopt, "me", "why").has_value());
    BOOST_REQUIRE(db.exec("INSERT INTO account_logon (account_id, ip, logged_at) VALUES (2, '10.0.0.1', 6)").has_value());
    BOOST_REQUIRE(db.exec("DELETE FROM account WHERE username = 'GONE'").has_value());

    auto const done = store::migrate(db, db::schema(), {.binary_version = "test", .now = 2, .backup = false});
    if (!done)
        BOOST_FAIL(store::describe(done.error()));
    auto const text = [&](std::string_view sql) {
        auto read = db.query(sql);
        BOOST_REQUIRE((read && read->next().value_or(false)));
        return read->text(0);
    };
    BOOST_TEST(text("SELECT clients FROM account WHERE username = 'OLD'") == "classic");
    BOOST_TEST(text("SELECT clients FROM account WHERE username = 'BURNING'") == "classic tbc");
    BOOST_TEST(text("SELECT clients FROM account WHERE username = 'USUAL'").empty());
    BOOST_TEST(db.scalar_int64("SELECT count(*) FROM account_ban WHERE account_id = 1")->value_or(0) == 1);
    BOOST_TEST(db.scalar_int64("SELECT count(*) FROM account_logon WHERE account_id = 2")->value_or(0) == 1);
    BOOST_TEST(db.scalar_int64("SELECT client_build FROM account_logon WHERE account_id = 2")->value_or(1) == 0); // it was not kept
    BOOST_REQUIRE(db.exec("INSERT INTO account (username, salt, verifier, created_at) VALUES ('NEXT', ?, ?, 8)", bytes(32),
                      bytes(32)).has_value());
    BOOST_TEST(db.last_insert_id() == 5); // never GONE's
    // What refers to an account still does.
    BOOST_REQUIRE(db.exec("DELETE FROM account WHERE username = 'OLD'").has_value());
    BOOST_TEST(db.scalar_int64("SELECT count(*) FROM account_ban")->value_or(1) == 0);
}

// Version 2 had what a realm is said to be among its flags.
BOOST_AUTO_TEST_CASE(realms_of_the_second_version_keep_their_state)
{
    TestDatabase place{false};
    auto& db = *place;
    auto second = db::schema();
    second.migrations.resize(2);
    BOOST_REQUIRE(store::migrate(db, second, {.binary_version = "test", .now = 1, .backup = false}).has_value());
    int id = 0;
    for (int const flags : {0, 0x20, 0x44, 0x80, 0xC4, 0x02})
        BOOST_REQUIRE(db.exec("INSERT INTO realm (realm_id, name, name_key, flags) VALUES (?, ?, ?, ?)", ++id, std::format("R{}", id),
                          std::format("r{}", id), flags).has_value());
    auto const done = store::migrate(db, db::schema(), {.binary_version = "test", .now = 2, .backup = false});
    if (!done)
        BOOST_FAIL(store::describe(done.error()));
    auto const read = db::read_realms(db);
    BOOST_REQUIRE((read && read->realms.size() == 6u));
    using State = RealmState;
    std::array<std::pair<State, int>, 6> const expected{{{State::normal, 0}, {State::recommended, 0}, {State::new_realm, 4}, {State::full, 0}, {State::full, 4}, {State::normal, 0}}};
    for (std::size_t i = 0; i < expected.size(); ++i)
    {
        BOOST_TEST((read->realms[i].state == expected[i].first), i);
        BOOST_TEST(int{read->realms[i].flags} == expected[i].second, i);
        BOOST_TEST(read->realms[i].max_players == 0u);
    }
}

// Version 6 is what it was: the tables of the rules that came after it are each made by a later one. And what is changed of the rules goes through.
BOOST_AUTO_TEST_CASE(rules_of_the_sixth_version_get_the_tables_of_the_quests)
{
    auto sixth = db::schema();
    sixth.migrations.resize(6);
    auto const before = store::model_of(sixth).value();
    std::vector<std::string> names;
    for (auto const& one : before.tables)
        names.push_back(one.name);
    std::ranges::sort(names);
    std::vector<std::string> const then{"account", "account_ban", "account_logon", "class_level", "experience", "ip_ban", "race_bonus", "realm", "realm_build", "rule", "rule_change",
        "secret", "setting", "start_button", "start_place", "start_stat"};
    BOOST_TEST(names == then, boost::test_tools::per_element());
    auto seventh = db::schema();
    seventh.migrations.resize(7);
    auto const after = store::model_of(seventh).value();
    BOOST_TEST(after.tables.size() == before.tables.size() + 2);

    TestDatabase old{false};
    BOOST_REQUIRE(store::migrate(*old, sixth, {.binary_version = "test", .now = 1, .backup = false}).has_value());
    BOOST_REQUIRE(!old->table_exists("quest_experience").value());
    BOOST_REQUIRE(old->exec("INSERT INTO experience (game_id, level_id, experience) VALUES (0, 1, 400)").has_value());
    for (auto const* const word : {"mod", "admin"})
        BOOST_REQUIRE(old->exec("INSERT INTO rule_change (realm_id, table_name, row_key, column_name, multiplies, new_value, author_kind, author, changed_at) VALUES "
                                "(3, 'experience', '0/1', 'experience', 0, '401', 1, ?, 9)", word).has_value());
    auto const done = store::migrate(*old, db::schema(), {.binary_version = "test", .now = 2, .backup = false});
    if (!done)
        BOOST_FAIL(store::describe(done.error()));
    BOOST_TEST(done->from == 6u);
    BOOST_TEST(old->scalar_int64("SELECT COUNT(*) FROM rule_change WHERE realm_id = 3 AND new_value = '401' AND changed_at = 9")->value_or(0) == 2);
    BOOST_TEST(old->scalar_int64("SELECT experience FROM experience WHERE game_id = 0 AND level_id = 1")->value_or(0) == 400);
    // The same tables as a new one, and they take the same rows.
    TestDatabase fresh;
    for (auto* const db : {&*old, &*fresh})
        for (auto const& [name, value] : {std::pair{"quest_experience", "experience"}, {"quest_money", "money"}})
        {
            auto const add = std::format("INSERT INTO {} (game_id, level_id, difficulty_id, {}) VALUES (1, 30, 2, 0)", name, value);
            BOOST_TEST(db->exec(add).has_value(), name);
            BOOST_TEST(refused(db->exec(add)), name); // one row for each
        }
    if (test_engine() == store::Engine::sqlite)
    {
        auto const all_of = [](store::Database& db) {
            std::vector<std::string> out;
            auto read = db.query("SELECT sql FROM sqlite_master WHERE sql IS NOT NULL ORDER BY name");
            BOOST_REQUIRE(read.has_value());
            while (read->next().value())
                out.emplace_back(read->text(0));
            return out;
        };
        auto const made = all_of(*fresh);
        BOOST_TEST(made.size() >= after.tables.size());
        BOOST_TEST(all_of(*old) == made, boost::test_tools::per_element());
    }
}

// One of the version 7 gets the table of the shares, and keeps the rest: the quests somebody filled, what is changed.
BOOST_AUTO_TEST_CASE(the_shares_of_the_power_come_with_the_eighth_version)
{
    auto seventh = db::schema();
    seventh.migrations.resize(7);
    auto eighth = db::schema();
    eighth.migrations.resize(8);
    BOOST_TEST(store::model_of(eighth).value().tables.size() == store::model_of(seventh).value().tables.size() + 1);

    TestDatabase old{false};
    BOOST_REQUIRE(store::migrate(*old, seventh, {.binary_version = "test", .now = 1, .backup = false}).has_value());
    BOOST_REQUIRE(!old->table_exists("spell_power").value());
    BOOST_REQUIRE(old->exec("INSERT INTO quest_money (game_id, level_id, difficulty_id, money) VALUES (1, 30, 2, 45)").has_value());
    BOOST_REQUIRE(old->exec("INSERT INTO rule_change (realm_id, table_name, row_key, column_name, multiplies, new_value, author_kind, author, changed_at) VALUES "
                            "(3, 'quest_money', '1/30/2', 'money', 0, '46', 0, 'mod', 9)").has_value());
    auto const done = store::migrate(*old, eighth, {.binary_version = "test", .now = 2, .backup = false});
    if (!done)
        BOOST_FAIL(store::describe(done.error()));
    BOOST_TEST(done->from == 7u);
    BOOST_TEST(done->to == 8u);
    BOOST_TEST(old->scalar_int64("SELECT money FROM quest_money WHERE game_id = 1")->value_or(0) == 45);
    BOOST_TEST(old->scalar_int64("SELECT COUNT(*) FROM rule_change WHERE new_value = '46'")->value_or(0) == 1);
    auto const add = "INSERT INTO spell_power (game_id, spell_id, effect_id, spell_share, attack_share, attack_share_1, attack_share_2, attack_share_3, attack_share_4, "
                     "attack_share_5, attack_dice) VALUES (1, 27085, 1, 0.119, 0, 0, 0, 0, 0, 0, 0)";
    BOOST_TEST(old->exec(add).has_value());
    BOOST_TEST(refused(old->exec(add))); // one row for each effect
}

// The ninth: what the weather is like. The table of the quests, the changes: still there.
BOOST_AUTO_TEST_CASE(the_weather_comes_with_the_ninth_version)
{
    auto eighth = db::schema();
    eighth.migrations.resize(8);
    auto ninth = db::schema();
    ninth.migrations.resize(9);
    BOOST_TEST(store::model_of(ninth).value().tables.size() == store::model_of(eighth).value().tables.size() + 1);

    TestDatabase old{false};
    BOOST_REQUIRE(store::migrate(*old, eighth, {.binary_version = "test", .now = 1, .backup = false}).has_value());
    BOOST_REQUIRE(!old->table_exists("weather").value());
    BOOST_REQUIRE(old->exec("INSERT INTO rule_change (realm_id, table_name, row_key, column_name, multiplies, new_value, author_kind, author, changed_at) VALUES "
                            "(3, 'quest_money', '1/30/2', 'money', 0, '46', 0, 'mod', 9)").has_value());
    auto const done = store::migrate(*old, ninth, {.binary_version = "test", .now = 2, .backup = false});
    if (!done)
        BOOST_FAIL(store::describe(done.error()));
    BOOST_TEST(done->from == 8u);
    BOOST_TEST(done->to == 9u);
    BOOST_TEST(old->scalar_int64("SELECT COUNT(*) FROM rule_change WHERE new_value = '46'")->value_or(0) == 1);
    auto const add = "INSERT INTO weather (game_id, area_id, kind, spring, summer, autumn, winter) VALUES (1, 3521, 87, 100, 100, 100, 12.5)";
    BOOST_TEST(old->exec(add).has_value());
    BOOST_TEST(refused(old->exec(add))); // one row for each area
}

// The tenth: what carries the players in flight, and where their flights go from path to path. The table of the weather, the changes: still there.
BOOST_AUTO_TEST_CASE(the_flights_come_with_the_tenth_version)
{
    auto ninth = db::schema();
    ninth.migrations.resize(9);
    auto tenth = db::schema();
    tenth.migrations.resize(10);
    BOOST_TEST(store::model_of(tenth).value().tables.size() == store::model_of(ninth).value().tables.size() + 2);

    TestDatabase old{false};
    BOOST_REQUIRE(store::migrate(*old, ninth, {.binary_version = "test", .now = 1, .backup = false}).has_value());
    BOOST_REQUIRE(!old->table_exists("flight_mount").value());
    BOOST_REQUIRE(old->exec("INSERT INTO rule_change (realm_id, table_name, row_key, column_name, multiplies, new_value, author_kind, author, changed_at) VALUES "
                            "(3, 'weather', '1/12', 'winter', 0, '46', 0, 'mod', 9)").has_value());
    auto const done = store::migrate(*old, tenth, {.binary_version = "test", .now = 2, .backup = false});
    if (!done)
        BOOST_FAIL(store::describe(done.error()));
    BOOST_TEST(done->from == 9u);
    BOOST_TEST(done->to == 10u);
    BOOST_TEST(old->scalar_int64("SELECT COUNT(*) FROM rule_change WHERE new_value = '46'")->value_or(0) == 1);
    for (auto const* const add : {"INSERT INTO flight_mount (game_id, creature_id, display, speed) VALUES (2, 26899, 23522, 45.5)",
             "INSERT INTO flight_junction (game_id, path_id, from_start, from_end) VALUES (2, 12, 16, 2)"})
    {
        BOOST_TEST(old->exec(add).has_value(), add);
        BOOST_TEST(refused(old->exec(add))); // one row for each
    }
}

// The eleventh: the ships. The flights, the changes: still there.
BOOST_AUTO_TEST_CASE(the_ships_come_with_the_eleventh_version)
{
    auto tenth = db::schema();
    tenth.migrations.resize(10);
    auto eleventh = db::schema();
    eleventh.migrations.resize(11);
    BOOST_TEST(store::model_of(eleventh).value().tables.size() == store::model_of(tenth).value().tables.size() + 1);

    TestDatabase old{false};
    BOOST_REQUIRE(store::migrate(*old, tenth, {.binary_version = "test", .now = 1, .backup = false}).has_value());
    BOOST_REQUIRE(!old->table_exists("ship").value());
    BOOST_REQUIRE(old->exec("INSERT INTO rule_change (realm_id, table_name, row_key, column_name, multiplies, new_value, author_kind, author, changed_at) VALUES "
                            "(3, 'flight_mount', '2/541', 'speed', 0, '46', 0, 'mod', 9)").has_value());
    auto const done = store::migrate(*old, eleventh, {.binary_version = "test", .now = 2, .backup = false});
    if (!done)
        BOOST_FAIL(store::describe(done.error()));
    BOOST_TEST(done->from == 10u);
    BOOST_TEST(done->to == 11u);
    BOOST_TEST(old->scalar_int64("SELECT COUNT(*) FROM rule_change WHERE new_value = '46'")->value_or(0) == 1);
    std::string const add = "INSERT INTO ship (game_id, ship_id, path, speed, acceleration, display, rocks) VALUES (2, 176231, 292, 30, 1, 3015, 1)";
    BOOST_TEST(old->exec(add).has_value());
    BOOST_TEST(refused(old->exec(add))); // one row for each
}

// The twelfth: what the places are worth. The ships, the changes: still there.
BOOST_AUTO_TEST_CASE(the_worth_of_the_places_comes_with_the_twelfth_version)
{
    auto eleventh = db::schema();
    eleventh.migrations.resize(11);
    auto twelfth = db::schema();
    twelfth.migrations.resize(12);
    BOOST_TEST(store::model_of(twelfth).value().tables.size() == store::model_of(eleventh).value().tables.size() + 1);

    TestDatabase old{false};
    BOOST_REQUIRE(store::migrate(*old, eleventh, {.binary_version = "test", .now = 1, .backup = false}).has_value());
    BOOST_REQUIRE(!old->table_exists("explore_experience").value());
    BOOST_REQUIRE(old->exec("INSERT INTO rule_change (realm_id, table_name, row_key, column_name, multiplies, new_value, author_kind, author, changed_at) VALUES "
                            "(3, 'ship', '2/176231', 'speed', 0, '46', 0, 'mod', 9)").has_value());
    auto const done = store::migrate(*old, twelfth, {.binary_version = "test", .now = 2, .backup = false});
    if (!done)
        BOOST_FAIL(store::describe(done.error()));
    BOOST_TEST(done->from == 11u);
    BOOST_TEST(done->to == 12u);
    BOOST_TEST(old->scalar_int64("SELECT COUNT(*) FROM rule_change WHERE new_value = '46'")->value_or(0) == 1);
    std::string const add = "INSERT INTO explore_experience (game_id, level_id, experience) VALUES (2, 80, 2200)";
    BOOST_TEST(old->exec(add).has_value());
    BOOST_TEST(refused(old->exec(add))); // one row for each level
}

// The thirteenth: a realm has its message of the day, none for those that are there.
BOOST_AUTO_TEST_CASE(the_message_of_the_day_comes_with_the_thirteenth_version)
{
    auto twelfth = db::schema();
    twelfth.migrations.resize(12);
    auto thirteenth = db::schema();
    thirteenth.migrations.resize(13);
    TestDatabase old{false};
    BOOST_REQUIRE(store::migrate(*old, twelfth, {.binary_version = "test", .now = 1, .backup = false}).has_value());
    BOOST_REQUIRE(old->exec("INSERT INTO realm (realm_id, name, name_key, max_players) VALUES (3, 'Old', 'old', 500)").has_value());
    auto const done = store::migrate(*old, thirteenth, {.binary_version = "test", .now = 2, .backup = false});
    if (!done)
        BOOST_FAIL(store::describe(done.error()));
    BOOST_TEST((done->from == 12u && done->to == 13u));
    auto const motd = [&] {
        auto read = old->query("SELECT motd FROM realm WHERE realm_id = 3 AND max_players = 500");
        BOOST_REQUIRE((read && read->next().value_or(false)));
        return read->text(0);
    };
    BOOST_TEST(motd().empty());
    // As long as it may be, in letters of two bytes, on two lines.
    std::string longest = "\n";
    while (longest.size() + 2 <= link::limits::motd)
        longest += "\xC3\xA9";
    BOOST_REQUIRE(old->exec("UPDATE realm SET motd = ? WHERE realm_id = 3", longest).has_value());
    BOOST_TEST(motd() == longest);
}

// The fourteenth: what comes with the spells, what the forms look like. The worth of the places, the changes: still there.
BOOST_AUTO_TEST_CASE(the_spells_and_the_forms_come_with_the_fourteenth_version)
{
    auto thirteenth = db::schema();
    thirteenth.migrations.resize(13);
    auto fourteenth = db::schema();
    fourteenth.migrations.resize(14);
    BOOST_TEST(store::model_of(fourteenth).value().tables.size() == store::model_of(thirteenth).value().tables.size() + 4);

    TestDatabase old{false};
    BOOST_REQUIRE(store::migrate(*old, thirteenth, {.binary_version = "test", .now = 1, .backup = false}).has_value());
    BOOST_REQUIRE(!old->table_exists("form_look").value());
    BOOST_REQUIRE(old->exec("INSERT INTO rule_change (realm_id, table_name, row_key, column_name, multiplies, new_value, author_kind, author, changed_at) VALUES "
                            "(3, 'explore_experience', '2/80', 'experience', 0, '46', 0, 'mod', 9)").has_value());
    auto const done = store::migrate(*old, fourteenth, {.binary_version = "test", .now = 2, .backup = false});
    if (!done)
        BOOST_FAIL(store::describe(done.error()));
    BOOST_TEST((done->from == 13u && done->to == 14u));
    BOOST_TEST(old->scalar_int64("SELECT COUNT(*) FROM rule_change WHERE new_value = '46'")->value_or(0) == 1);
    for (auto const* const add : {"INSERT INTO spell_companion (game_id, spell_id, place_id, companion, comes) VALUES (2, 642, 1, 61987, 1)",
             "INSERT INTO form_look (game_id, form_id, race_id, display, colour_of) VALUES (2, 1, 4, 892, 1)",
             "INSERT INTO form_colour (game_id, form_id, race_id, gender_id, colour_id, display) VALUES (2, 1, 4, 0, 0, 29407)",
             "INSERT INTO form_spell (game_id, form_id, place_id, spell) VALUES (2, 1, 1, 3025)"})
    {
        BOOST_TEST(old->exec(add).has_value(), add);
        BOOST_TEST(refused(old->exec(add))); // one row for each
    }
}

// The fifteenth: what breaks a fear, how far a class dodges. The forms, the changes: still there.
BOOST_AUTO_TEST_CASE(what_breaks_a_fear_comes_with_the_fifteenth_version)
{
    auto fourteenth = db::schema();
    fourteenth.migrations.resize(14);
    auto fifteenth = db::schema();
    fifteenth.migrations.resize(15);
    BOOST_TEST(store::model_of(fifteenth).value().tables.size() == store::model_of(fourteenth).value().tables.size() + 2);

    TestDatabase old{false};
    BOOST_REQUIRE(store::migrate(*old, fourteenth, {.binary_version = "test", .now = 1, .backup = false}).has_value());
    BOOST_REQUIRE(!old->table_exists("control_break").value());
    BOOST_REQUIRE(old->exec("INSERT INTO rule_change (realm_id, table_name, row_key, column_name, multiplies, new_value, author_kind, author, changed_at) VALUES "
                            "(3, 'form_look', '2/5/6', 'display', 0, '46', 0, 'mod', 9)").has_value());
    auto const done = store::migrate(*old, fifteenth, {.binary_version = "test", .now = 2, .backup = false});
    if (!done)
        BOOST_FAIL(store::describe(done.error()));
    BOOST_TEST((done->from == 14u && done->to == 15u));
    BOOST_TEST(old->scalar_int64("SELECT COUNT(*) FROM rule_change WHERE new_value = '46'")->value_or(0) == 1);
    for (auto const* const add : {"INSERT INTO control_break (game_id, level_id, damage) VALUES (2, 80, 3200)",
             "INSERT INTO class_avoidance (game_id, class_id, dodge_most, parry_most, missed_most, slope) VALUES (2, 1, 88.129021, 47.003525, 16, 0.956)"})
    {
        BOOST_TEST(old->exec(add).has_value(), add);
        BOOST_TEST(refused(old->exec(add))); // one row for each
    }
}

// The sixteenth: the bodies of the models.
BOOST_AUTO_TEST_CASE(the_bodies_come_with_the_sixteenth_version)
{
    auto fifteenth = db::schema();
    fifteenth.migrations.resize(15);
    auto sixteenth = db::schema();
    sixteenth.migrations.resize(16);
    BOOST_TEST(store::model_of(sixteenth).value().tables.size() == store::model_of(fifteenth).value().tables.size() + 1);

    TestDatabase old{false};
    BOOST_REQUIRE(store::migrate(*old, fifteenth, {.binary_version = "test", .now = 1, .backup = false}).has_value());
    BOOST_REQUIRE(!old->table_exists("body").value());
    BOOST_REQUIRE(store::migrate(*old, sixteenth, {.binary_version = "test", .now = 2, .backup = false}).has_value());
    auto const* const add = "INSERT INTO body (game_id, model_id, radius, reach) VALUES (0, 59, 0.722, 3)";
    BOOST_TEST(old->exec(add).has_value());
    BOOST_TEST(refused(old->exec(add))); // one row for each
}

BOOST_AUTO_TEST_CASE(the_database_of_another_program_is_refused)
{
    TestDatabase place{false};
    store::Schema const other{0x1234, {{1, "other", {store::create_table(store::table("account",
                                                        {store::integer("id").primary_key()}))}}}};
    BOOST_REQUIRE(store::migrate(*place, other, {.binary_version = "other", .now = 1, .backup = false}).has_value());
    auto const refusal = db::migrate(*place, "test", data_epoch);
    BOOST_REQUIRE(!refusal.has_value());
    BOOST_TEST(static_cast<int>(refusal.error().kind) == static_cast<int>(store::ErrorKind::not_our_database));
    BOOST_TEST(!place->table_exists("account_ban").value_or(true));
}

BOOST_AUTO_TEST_CASE(account_constraints)
{
    TestDatabase place;
    auto& db = *place;
    auto const insert = [&](std::string_view name, std::size_t salt, std::size_t verifier, int gm_level = 0) {
        return db.exec("INSERT INTO account (username, salt, verifier, security_level, created_at) VALUES (?, ?, ?, ?, 0)", name,
            bytes(salt), bytes(verifier), gm_level);
    };
    BOOST_TEST(refused(insert("lower", 32, 32)));
    BOOST_TEST(refused(insert("MiXED", 32, 32)));
    BOOST_TEST(refused(insert("", 32, 32)));
    BOOST_TEST(refused(insert("SHORT", 31, 32)));
    BOOST_TEST(!insert("SHORT", 32, 33).has_value());
    BOOST_TEST(refused(insert("GOD", 32, 32, 4)));
    BOOST_TEST(insert("FIRST", 32, 32).has_value());
    BOOST_TEST(refused(insert("FIRST", 32, 32)));

    // An id is never given twice, whatever was deleted; one brought by an import moves the next ones on.
    BOOST_REQUIRE(insert("SECOND", 32, 32).has_value());
    auto const second = db.last_insert_id();
    BOOST_REQUIRE(db.exec("DELETE FROM account WHERE account_id = ?", second).has_value());
    BOOST_REQUIRE(insert("THIRD", 32, 32).has_value());
    BOOST_TEST(db.last_insert_id() > second);
    BOOST_REQUIRE(db.exec("INSERT INTO account (account_id, username, salt, verifier, created_at) VALUES (1000, 'IMPORTED', "
                          "?, ?, 0)",
                        bytes(32), bytes(32))
                      .has_value());
    BOOST_REQUIRE(db.continue_ids("account", "account_id").has_value());
    BOOST_REQUIRE(db.exec("DELETE FROM account WHERE account_id = 1000").has_value());
    BOOST_REQUIRE(insert("NEXT", 32, 32).has_value());
    BOOST_TEST(db.last_insert_id() == 1001);
}

BOOST_AUTO_TEST_CASE(realm_constraints)
{
    TestDatabase place;
    auto& db = *place;
    auto const insert = [&](int id, std::string_view name) {
        return db.exec("INSERT INTO realm (realm_id, name, name_key) VALUES (?, ?, ?)", id, name, db::ascii_lower(name));
    };
    BOOST_TEST(insert(1, "One").has_value());
    BOOST_TEST(insert(255, "Last").has_value());
    BOOST_TEST(refused(insert(256, "Too far")));
    BOOST_TEST(refused(insert(0, "Zero")));
    BOOST_TEST(refused(insert(2, "ONE"))); // names are unique without case
    BOOST_TEST(refused(db.exec("UPDATE realm SET port = 0 WHERE realm_id = 1")));
    BOOST_TEST(refused(db.exec("UPDATE realm SET allowed_security = 4 WHERE realm_id = 1")));
    BOOST_TEST(db.exec("INSERT INTO realm_build (realm_id, build) VALUES (1, 8606)").has_value());
    BOOST_TEST(refused(db.exec("INSERT INTO realm_build (realm_id, build) VALUES (1, 8606)")));
    BOOST_TEST(refused(db.exec("INSERT INTO realm_build (realm_id, build) VALUES (1, 0)")));

    // They go with their realm.
    BOOST_REQUIRE(db.exec("DELETE FROM realm WHERE realm_id = 1").has_value());
    BOOST_TEST(db.scalar_int64("SELECT count(*) FROM realm_build")->value_or(-1) == 0);
}

BOOST_AUTO_TEST_CASE(deleting_an_account_deletes_what_refers_to_it)
{
    TestDatabase place;
    auto& db = *place;
    BOOST_REQUIRE(fill_accounts_and_realms(db).has_value());
    BOOST_REQUIRE(db::add_logon(db, player_id, "1.2.3.4", 5).has_value());
    BOOST_REQUIRE(db::add_logon(db, gm_id, "1.2.3.4", 5).has_value());
    BOOST_REQUIRE(db::add_account_ban(db, player_id, 5, std::nullopt, "", "").has_value());
    BOOST_TEST(!db::add_logon(db, 99, "x", 1).has_value());
    BOOST_TEST(!db::add_account_ban(db, 99, 5, std::nullopt, "", "").has_value());

    BOOST_REQUIRE(db::mark_to_erase(db, player_id, 6).has_value());
    BOOST_REQUIRE(db::erase_account(db, player_id).value_or(false));
    BOOST_TEST(db.scalar_int64("SELECT count(*) FROM account_logon")->value_or(-1) == 1);
    BOOST_TEST(db.scalar_int64("SELECT count(*) FROM account_ban")->value_or(-1) == 2);
    BOOST_TEST(db.scalar_int64("SELECT count(*) FROM account")->value_or(-1) == 8);
}

BOOST_AUTO_TEST_CASE(login_secret_is_made_once)
{
    TestDatabase place;
    crypto::SeededRandom random{7};
    auto const first = db::login_secret(*place, random, data_epoch);
    BOOST_REQUIRE(first.has_value());
    auto const second = db::login_secret(*place, random, data_epoch + 100);
    BOOST_REQUIRE(second.has_value());
    BOOST_TEST(*first == *second);

    TestDatabase other;
    auto const elsewhere = db::login_secret(*other, random, data_epoch);
    BOOST_REQUIRE(elsewhere.has_value());
    BOOST_TEST(*elsewhere != *first);
}

// A unit that fails takes nothing with it but itself: alone, or inside a transaction that already wrote and that goes on, as in
// a batch of the writer.
BOOST_AUTO_TEST_CASE(a_unit_is_all_or_nothing)
{
    TestDatabase place;
    auto& db = *place;
    auto const ban = [&](std::string_view ip) { return db::ban_address(db, ip, 1, std::nullopt, "", "", true).has_value(); };
    auto const count = [&] { return db.scalar_int64("SELECT count(*) FROM ip_ban")->value_or(-1); };
    using Done = cm::expected<void, store::Error>;
    auto const good = [&](std::string_view ip) {
        return db::atomically(db, [&]() -> Done { return ban(ip) ? Done{} : cm::unexpected(store::Error{}); }).has_value();
    };
    auto const bad = [&](std::string_view ip) {
        return db::atomically(db, [&]() -> Done {
            BOOST_TEST(ban(ip));
            BOOST_TEST(!db.exec("INSERT INTO realm (realm_id, name, name_key) VALUES (0, 'x', 'x')").has_value());
            return cm::unexpected(store::Error{});
        }).has_value();
    };
    BOOST_TEST(good("a"));
    BOOST_TEST(!bad("b"));
    BOOST_TEST(!db.in_transaction());
    BOOST_TEST(count() == 1);

    auto tx = db.begin();
    BOOST_REQUIRE(tx.has_value());
    BOOST_REQUIRE(db.savepoint().has_value()); // the writer's, around its job
    BOOST_TEST(ban("c"));
    BOOST_TEST(good("d"));
    BOOST_TEST(!bad("e"));
    BOOST_TEST(good("f"));
    BOOST_TEST(ban("g"));
    BOOST_TEST(count() == 5);
    BOOST_REQUIRE(db.release_savepoint().has_value());
    BOOST_REQUIRE(tx->commit().has_value());
    BOOST_TEST(count() == 5);
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_AUTO_TEST_SUITE(login_settings_table)

// Every duration carries its unit in its key.
BOOST_AUTO_TEST_CASE(setting_keys_carry_their_unit)
{
    for (auto const& def : setting::all)
    {
        if (def.description.starts_with("Seconds"))
            BOOST_TEST(def.key.ends_with("_s"), def.key);
        if (def.description.starts_with("Milliseconds"))
            BOOST_TEST(def.key.ends_with("_ms"), def.key);
    }
}

BOOST_AUTO_TEST_CASE(empty_table_gives_the_documented_defaults)
{
    TestDatabase place;
    auto const settings = db::load_settings(*place);
    if (!settings.has_value())
        BOOST_FAIL(store::describe(settings.error()));
    BOOST_TEST(settings->text(setting::login_address) == "0.0.0.0");
    BOOST_TEST(settings->integer(setting::login_port) == 3724);
    BOOST_TEST(settings->text(setting::log_level) == "info");

    db::ServerSecret secret{};
    secret[0] = 9;
    auto const login = login_settings(*settings, secret);
    BOOST_TEST(login.server_secret[0] == 9);
    BOOST_TEST(!login.strict_version_check);
    BOOST_TEST(login.step_timeout.count() == 30);
    BOOST_TEST(login.challenge_timeout.count() == 10);
    BOOST_TEST(login.authenticated_timeout.count() == 120);
    BOOST_TEST(login.refused_timeout.count() == 5);
    BOOST_TEST(login.session_key_lifetime.count() == 86400);
    BOOST_TEST(login.totp_window == 1u);
    BOOST_TEST(!login.hide_offline_realms);

    auto const policy = wrong_pass_policy(*settings);
    BOOST_TEST(policy.max_count == 10u);
    BOOST_TEST(policy.ban_time.count() == 600);
    BOOST_TEST((policy.target == WrongPassPolicy::Target::ip));
}

BOOST_AUTO_TEST_CASE(stored_settings_reach_the_login)
{
    TestDatabase place;
    auto& db = *place;
    BOOST_REQUIRE(set_test_settings(db, 4000).has_value());
    auto settings = db::load_settings(db);
    BOOST_REQUIRE(settings.has_value());
    BOOST_TEST(settings->integer(setting::login_port) == 4000);
    BOOST_TEST(settings->text(setting::login_address) == "127.0.0.1");
    BOOST_REQUIRE(settings->set(db, "login.totp_window", "0", data_epoch).has_value());
    BOOST_REQUIRE(settings->set(db, "login.strict_version_check", "yes", data_epoch).has_value());
    BOOST_TEST(!settings->set(db, "wrong_pass.ban_type", "everything", data_epoch).has_value());
    BOOST_TEST(!settings->set(db, "login.port", "65536", data_epoch).has_value());

    auto const login = login_settings(*settings, db::ServerSecret{});
    BOOST_TEST(login.step_timeout.count() == 3);
    BOOST_TEST(login.totp_window == 0u);
    BOOST_TEST(login.strict_version_check);
    auto const policy = wrong_pass_policy(*settings);
    BOOST_TEST(policy.max_count == 3u);
    BOOST_TEST(policy.ban_time.count() == 3600);
    BOOST_TEST((policy.target == WrongPassPolicy::Target::account));
}

BOOST_AUTO_TEST_CASE(every_key_is_unique_and_described)
{
    std::vector<std::string_view> keys;
    for (auto const& def : setting::all)
    {
        BOOST_TEST(!def.description.empty(), def.key);
        BOOST_TEST((std::ranges::find(keys, def.key) == keys.end()), def.key);
        keys.push_back(def.key);
    }
}

BOOST_AUTO_TEST_SUITE_END()
