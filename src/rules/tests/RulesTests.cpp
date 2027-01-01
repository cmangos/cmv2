// SPDX-License-Identifier: MIT
// The rules: the original, what is changed of it and by whom, what is told of it, on SQLite or on the server of CM_TEST_ENGINE ("mysql", "postgresql").
#define BOOST_TEST_MODULE cm_rules
#include <boost/test/included/unit_test.hpp>

#include <cm/test/Parts.h>

#include "rules/Game.h"
#include "rules/Wire.h"

#include <cm/test/Server.h>
#include <cm/test/TempDir.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

using namespace cm;
using namespace cm::rules;

namespace
{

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
    static constexpr std::int64_t realm = 1;
    cm::test::TempDir dir{"cm_rules"};
    std::unique_ptr<cm::test::PreparedDatabase> server;
    store::Place place = dir / "rules.db";
    std::unique_ptr<store::Database> db;
    AllRows whole = originals().value();
    Author const admin{.who = Who::administrator, .name = "cyb"};
    Author const mod{.who = Who::mod, .name = "long duels"};
    Author const event{.who = Who::event, .name = "tournament"};

    Base()
    {
        if (engine() != store::Engine::sqlite)
        {
            server = std::make_unique<cm::test::PreparedDatabase>(engine(), "rules", [this](store::ServerOptions const& where) {
                place = where;
                open();
                db.reset();
                return true;
            });
            place = server->options();
        }
        open();
    }
    void open()
    {
        db.reset();
        auto const* const file = std::get_if<std::filesystem::path>(&place);
        auto opened = file != nullptr ? store::Database::open(*file) : store::Database::connect(std::get<store::ServerOptions>(place));
        BOOST_REQUIRE_MESSAGE(opened, (opened ? std::string{} : store::describe(opened.error())));
        db = std::make_unique<store::Database>(std::move(*opened));
        auto const made = store::migrate(*db, {0x54455354, {{1, "the rules", make_tables()}, {2, "the quests", {make_table(Table::quest_experience), make_table(Table::quest_money)}}, {3, "the spells", {make_table(Table::spell_power)}}, {4, "the weather", {make_table(Table::weather)}}, {5, "the flights", {make_table(Table::flight_mount), make_table(Table::flight_junction)}}, {6, "the ships", {make_table(Table::ship)}}, {7, "the places", {make_table(Table::explore_experience)}},
                {8, "the spells and the forms", {make_table(Table::spell_companion), make_table(Table::form_look), make_table(Table::form_colour), make_table(Table::form_spell)}}, {9, "the controls and the classes", {make_table(Table::control_break), make_table(Table::class_avoidance)}}, {10, "the bodies", {make_table(Table::body)}}}}, {.binary_version = "test", .now = 100, .backup = false});
        BOOST_REQUIRE_MESSAGE(made, (made ? std::string{} : store::describe(made.error())));
        auto const written = write_originals(*db, whole);
        BOOST_REQUIRE_MESSAGE(written, (written ? std::string{} : store::describe(written.error())));
    }
    [[nodiscard]] Rules rules(std::int64_t of = realm) const { return read_rules(*db, of).value(); }
    [[nodiscard]] double distance(std::int64_t of = realm) const { return rules(of).of(Rule::duel_leave_distance); }
    void set(double value, Author const& by, std::int64_t of = every_realm, Rule rule = Rule::duel_leave_distance)
    {
        BOOST_REQUIRE(change(*db, cell_of(rule), of, How::sets, value, by, 200).has_value());
    }
    void times(double value, Author const& by, std::int64_t of = every_realm)
    {
        BOOST_REQUIRE(change(*db, cell_of(Rule::duel_leave_distance), of, How::multiplies, value, by, 200).has_value());
    }
    void by_hand(std::string const& rule, std::string const& value)
    {
        BOOST_REQUIRE(db->exec("INSERT INTO rule_change (realm_id, table_name, row_key, column_name, multiplies, new_value, author_kind, author, changed_at) VALUES "
                               "(0, 'rule', ?1, 'value', 0, ?2, 1, ?2, 0)", rule, value).has_value());
    }
};

} // namespace

BOOST_FIXTURE_TEST_SUITE(of_the_game, Base)

BOOST_AUTO_TEST_CASE(the_original_until_somebody_changes_it)
{
    BOOST_TEST((rules() == Rules{}));
    BOOST_TEST(distance() == 50);
    BOOST_TEST(db->scalar_int64("SELECT COUNT(*) FROM rule").value().value() == static_cast<std::int64_t>(all.size()));
    set(100.5, admin);
    BOOST_TEST(distance() == 100.5);
    BOOST_TEST(rules().of(Rule::duel_return_distance) == 40); // nothing else
    // The original is still there, and comes back.
    BOOST_TEST(db->scalar_int64("SELECT COUNT(*) FROM rule WHERE rule_name = 'duel.leave_distance' AND original = 50").value().value() == 1);
    BOOST_TEST(take_back(*db, cell_of(Rule::duel_leave_distance), every_realm, Who::administrator).value() == 1);
    BOOST_TEST(distance() == 50);
    BOOST_TEST(take_back(*db, cell_of(Rule::duel_leave_distance), every_realm, Who::administrator).value() == 0);
}

BOOST_AUTO_TEST_CASE(a_mod_then_an_administrator_then_an_event)
{
    set(60, mod);
    BOOST_TEST(distance() == 60);
    set(70, event);
    set(80, admin); // after, and yet under the event
    set(65, mod);
    BOOST_TEST(distance() == 70);
    BOOST_TEST_REQUIRE(changes(*db).value().size() == 3U); // one for each author
    BOOST_TEST(take_back(*db, event).value() == 1);
    BOOST_TEST(distance() == 80);
    BOOST_TEST(take_back(*db, admin).value() == 1);
    BOOST_TEST(distance() == 65);
    Author const other{.who = Who::mod, .name = "another"};
    set(90, other); // two mods: the last to speak
    BOOST_TEST(distance() == 90);
    set(66, mod);
    BOOST_TEST(distance() == 66);
}

// One and a half for the administrator; twice as much as long as an event lasts, and it is one and a half again.
BOOST_AUTO_TEST_CASE(an_event_multiplies_what_the_administrator_set)
{
    Author const other{.who = Who::event, .name = "week-end"};
    set(75, admin);
    times(2, event);
    BOOST_TEST(distance() == 150);
    times(1.5, other); // two at once
    BOOST_TEST(distance() == 225);
    set(80, admin); // meanwhile
    BOOST_TEST(distance() == 240);
    BOOST_TEST(take_back(*db, event).value() == 1); // whichever ends first
    BOOST_TEST(distance() == 120);
    BOOST_TEST(take_back(*db, other).value() == 1);
    BOOST_TEST(distance() == 80);
    times(100, event); // never beyond the bounds of the rule
    BOOST_TEST(distance() == 500);
}

BOOST_AUTO_TEST_CASE(for_one_realm_or_for_all)
{
    set(60, admin);
    set(70, admin, 2);
    BOOST_TEST(distance(1) == 60);
    BOOST_TEST(distance(2) == 70);
    set(61, admin); // for all, and last: the one of a realm stays its own
    BOOST_TEST(distance(1) == 61);
    BOOST_TEST(distance(2) == 70);
    set(90, mod, 1); // a mod, on one realm: under the administrator
    BOOST_TEST(distance(1) == 61);
    times(2, event, 1); // an event on one realm alone
    BOOST_TEST(distance(1) == 122);
    BOOST_TEST(distance(2) == 70);
    times(3, event); // on all the others too: not twice where it has its own
    BOOST_TEST(distance(1) == 122);
    BOOST_TEST(distance(2) == 210);
    BOOST_TEST(take_back(*db, event).value() == 2);
    BOOST_TEST(take_back(*db, cell_of(Rule::duel_leave_distance), 2, Who::administrator).value() == 1);
    BOOST_TEST(distance(2) == 61);
}

// Two people who run the same server: what one says of a realm holds, whatever the other says of all of them afterwards.
BOOST_AUTO_TEST_CASE(for_one_realm_whoever_the_administrator)
{
    Author const other{.who = Who::administrator, .name = "somebody else"};
    set(70, admin, 2);
    set(60, other);
    BOOST_TEST(distance(2) == 70);
    BOOST_TEST(distance(1) == 60);
    set(61, admin);
    BOOST_TEST(distance(2) == 70);
}

BOOST_AUTO_TEST_CASE(a_mod_goes_with_all_it_changed)
{
    set(60, mod);
    set(5, mod, 3, Rule::duel_countdown);
    set(20, admin, every_realm, Rule::duel_return_time);
    BOOST_TEST(take_back(*db, mod).value() == 2);
    BOOST_TEST(distance() == 50);
    BOOST_TEST(rules(3).of(Rule::duel_countdown) == 3);
    BOOST_TEST(rules().of(Rule::duel_return_time) == 20);
}

BOOST_AUTO_TEST_CASE(an_update_brings_the_originals_and_leaves_the_changes)
{
    set(100, admin);
    // As an older version had it: another original, a rule that is no more.
    BOOST_REQUIRE(db->exec("UPDATE rule SET original = 45 WHERE rule_name = 'duel.leave_distance'").has_value());
    BOOST_REQUIRE(db->exec("INSERT INTO rule (rule_name, original, min_value, max_value, unit, description) VALUES ('old', 1, 0, 2, '', '')").has_value());
    open();
    BOOST_TEST(db->scalar_int64("SELECT COUNT(*) FROM rule WHERE original = 45").value().value() == 0);
    BOOST_TEST(db->scalar_int64("SELECT COUNT(*) FROM rule").value().value() == static_cast<std::int64_t>(all.size()));
    BOOST_TEST(distance() == 100);
}

BOOST_AUTO_TEST_CASE(what_is_written_by_hand_and_makes_no_sense_changes_nothing)
{
    for (std::string const value : {"far", "", "1e9", "-3", "nan", "50 yards"})
    {
        by_hand("duel.leave_distance", value);
        BOOST_TEST(distance() == 50, value);
    }
    by_hand("no.such.rule", "5");
    set(60, mod); // and does not stand in the way of what does
    BOOST_TEST(distance() == 60);
}

BOOST_AUTO_TEST_CASE(the_tables_are_the_texts_of_ours_a_row_for_each)
{
    BOOST_TEST((original_rows(*db).value() == whole));
    for (auto const& def : tables)
        for (auto const& [key, values] : whole.at(static_cast<std::size_t>(def.table)))
        {
            BOOST_TEST_REQUIRE(fits(def, values), def.name << " " << text_of(def, key));
            BOOST_TEST_REQUIRE((key_of(def, text_of(def, key)) == key));
        }
    BOOST_TEST(db->scalar_int64("SELECT COUNT(*) FROM experience").value().value() == 59 + 69 + 79);
    BOOST_TEST(db->scalar_int64("SELECT experience FROM experience WHERE game_id = 0 AND level_id = 1").value().value() == 400);
    BOOST_TEST(db->scalar_int64("SELECT home_area FROM start_place WHERE game_id = 0 AND race_id = 3 AND class_id = 1").value().value() == 132);
    // Read back, they are what the texts say.
    for (auto const version : {link::Expansion::classic, link::Expansion::tbc, link::Expansion::wotlk})
    {
        auto const made = game_of(original_rows(*db).value(), {}, realm, version);
        BOOST_TEST_REQUIRE(made.base.has_value());
        auto const read = gamedata::BaseStats::read(CM_TABLES, version).value();
        auto const bars = gamedata::StartBars::read(std::filesystem::path{CM_TABLES} / "start_bars.txt").value();
        auto const places = gamedata::StartPlaces::read(std::filesystem::path{CM_TABLES} / "start_places.txt").value();
        auto const stats = gamedata::StartStats::read(std::filesystem::path{CM_TABLES} / "start_stats.txt").value();
        for (std::uint8_t level = 0; level <= 81; ++level)
            BOOST_TEST_REQUIRE(made.base->experience(level) == read.experience(level));
        for (std::uint8_t race = 1; race <= 11; ++race)
            for (std::uint8_t of_class = 1; of_class <= 11; ++of_class)
            {
                if (race == 9 || of_class == 10)
                    continue;
                for (std::uint8_t level = 1; level <= 80; ++level)
                    BOOST_TEST_REQUIRE((made.base->of(race, of_class, level) == read.of(race, of_class, level)));
                BOOST_TEST_REQUIRE((made.places.of(version, race, of_class) == places.of(version, race, of_class)));
                BOOST_TEST_REQUIRE((made.stats.of(version, race, of_class) == stats.of(version, race, of_class)));
                auto sorted = std::vector(bars.of(version, race, of_class).begin(), bars.of(version, race, of_class).end());
                std::ranges::sort(sorted, {}, &gamedata::StartButton::button);
                BOOST_TEST_REQUIRE(std::ranges::equal(made.bars.of(version, race, of_class), sorted));
            }
    }
}

BOOST_AUTO_TEST_CASE(a_table_is_changed_one_value_at_a_time)
{
    auto const wotlk = link::Expansion::wotlk;
    auto const game = [&](std::int64_t of = realm) { return game_of(original_rows(*db).value(), changes(*db).value(), of, wotlk); };
    auto const set_cell = [&](std::string const& table, std::string const& row, std::string const& column, double value, Author const& by, std::int64_t of = every_realm,
                              How how = How::sets) { BOOST_REQUIRE(change(*db, {table, row, column}, of, how, value, by, 200).has_value()); };
    // The undead priests alone begin elsewhere, on one realm.
    set_cell("start_place", "2/5/5", "map", 1, admin, 2);
    BOOST_TEST(game(2).places.of(wotlk, 5, 5)->map == 1U);
    BOOST_TEST(game(2).places.of(wotlk, 5, 8)->map == 0U);
    BOOST_TEST(game(1).places.of(wotlk, 5, 5)->map == 0U);
    // A level that takes half as much, as long as an event lasts.
    set_cell("experience", "2/10", "experience", 1001, admin);
    set_cell("experience", "2/10", "experience", 0.5, event, every_realm, How::multiplies);
    BOOST_TEST(game().base->experience(10) == 501U); // to the nearest
    BOOST_TEST(take_back(*db, event).value() == 1);
    BOOST_TEST(game().base->experience(10) == 1001U);
    // A button more, once both its values are given; one less.
    auto const before = game().bars.of(wotlk, 1, 1).size();
    set_cell("start_button", "2/1/1/20", "is_item", 1, mod);
    BOOST_TEST(game().bars.of(wotlk, 1, 1).size() == before);
    set_cell("start_button", "2/1/1/20", "action", 6948, mod);
    BOOST_TEST(game().bars.of(wotlk, 1, 1).size() == before + 1);
    set_cell("start_button", "2/1/1/0", "*", 0, mod);
    BOOST_TEST(game().bars.of(wotlk, 1, 1).size() == before);
    BOOST_TEST(take_back(*db, mod).value() == 3);
    BOOST_TEST(game().bars.of(wotlk, 1, 1).size() == before);
    // What makes no sense.
    for (Cell const& cell : {Cell{"experience", "2/10", "health"}, Cell{"experience", "2", "experience"}, Cell{"experience", "2/x", "experience"},
             Cell{"experience", "2/10/1", "experience"}, Cell{"nothing", "1", "x"}})
        BOOST_TEST(!makes_sense(cell, How::sets, 5), cell.table << " " << cell.row << " " << cell.column);
    BOOST_TEST(!makes_sense({"experience", "2/10", "experience"}, How::sets, 0));
    BOOST_TEST(!makes_sense({"experience", "2/10", "experience"}, How::sets, 1.5));
    BOOST_TEST(makes_sense({"start_place", "2/1/1", "x"}, How::sets, 1.5));
}

// The program has no amounts of the quests: none until somebody gives them, and then those of that version alone.
BOOST_AUTO_TEST_CASE(what_the_quests_give_is_given_by_others)
{
    using link::Expansion;
    auto const game = [&](Expansion version, std::int64_t of = realm) { return game_of(original_rows(*db).value(), changes(*db).value(), of, version); };
    auto const set_cell = [&](std::string const& table, std::string const& row, double value, Author const& by, std::int64_t of = every_realm, How how = How::sets) {
        auto const* const def = find_table(table);
        BOOST_REQUIRE((def != nullptr && def->values.size() == 1));
        Cell const cell{table, row, std::string{def->values[0].name}};
        BOOST_REQUIRE(makes_sense(cell, how, value));
        BOOST_REQUIRE(change(*db, cell, of, how, value, by, 200).has_value());
    };
    BOOST_TEST(whole.at(static_cast<std::size_t>(Table::quest_experience)).empty());
    BOOST_TEST(whole.at(static_cast<std::size_t>(Table::quest_money)).empty());
    for (auto const version : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
        BOOST_TEST((game(version).quests == rewards::QuestTables{}));

    set_cell("quest_experience", "1/30/2", 1230, mod);
    set_cell("quest_money", "1/30/2", 45, mod);
    set_cell("quest_money", "2/100/8", 46, mod);
    set_cell("quest_money", "2/101/8", 47, mod); // no such level, no such difficulty
    set_cell("quest_money", "2/100/9", 48, mod);
    auto const tbc = game(Expansion::tbc).quests;
    BOOST_TEST((tbc.experience(30, 2) == 1230U));
    BOOST_TEST((tbc.money(30, 2) == 45U));
    BOOST_TEST((tbc.experience(30, 3) == std::nullopt));
    BOOST_TEST((tbc.money(100, 8) == std::nullopt));
    BOOST_TEST((game(Expansion::classic).quests == rewards::QuestTables{}));
    rewards::QuestTables expected;
    expected.set_money(100, 8, 46);
    BOOST_TEST((game(Expansion::wotlk).quests == expected));
    // As any other: an administrator over the mod, an event over both, one realm apart; told over the link.
    set_cell("quest_experience", "1/30/2", 2000, admin, 2);
    set_cell("quest_experience", "1/30/2", 2, event, every_realm, How::multiplies);
    BOOST_TEST((game(Expansion::tbc).quests.experience(30, 2) == 2460U));
    BOOST_TEST((game(Expansion::tbc, 2).quests.experience(30, 2) == 4000U));
    auto const heard = from_wire(to_wire(changes(*db).value(), 2));
    BOOST_TEST((game_of(whole, heard, every_realm, Expansion::tbc).quests == game(Expansion::tbc, 2).quests));
    BOOST_TEST(take_back(*db, mod).value() == 5);
    BOOST_TEST((game(Expansion::tbc).quests == rewards::QuestTables{})); // twice nothing
    BOOST_TEST(!makes_sense({"quest_money", "1/30", "money"}, How::sets, 5));
    BOOST_TEST(!makes_sense({"quest_money", "1/30/2", "experience"}, How::sets, 5));
    BOOST_TEST(!makes_sense({"quest_money", "1/30/2", "money"}, How::sets, -5));
}

// Spells whose share was measured on official servers, and others that show how the text is read.
BOOST_AUTO_TEST_CASE(what_power_adds_to_the_spells)
{
    using combat::PowerShare;
    using link::Expansion;
    auto const of = [](Game const& game, Expansion version, std::uint32_t id, std::size_t effect, std::uint8_t points = 0) {
        gamedata::Spell spell;
        spell.id = id;
        return combat::power_share(version, game.powers, spell, effect, points).value();
    };
    auto const original = [&](Expansion version, std::uint32_t id, std::size_t effect, std::uint8_t points = 0) { return of(original_game(version), version, id, effect, points); };
    BOOST_TEST((original(Expansion::tbc, 42208, 0) == PowerShare{.spell = 0.143}));  // a wave of Blizzard
    BOOST_TEST((original(Expansion::tbc, 27072, 1) == PowerShare{.spell = 0.814}));  // Frostbolt, its second effect
    BOOST_TEST((original(Expansion::tbc, 27072, 0) == PowerShare{}));
    BOOST_TEST((original(Expansion::tbc, 27019, 1) == PowerShare{0, 0.15, 0.15}));   // Arcane Shot
    BOOST_TEST((original(Expansion::wotlk, 49045, 0) == PowerShare{0, 0.15, 0.15}));
    BOOST_TEST((original(Expansion::classic, 14287, 0) == PowerShare{.spell = 0.429})); // it was of the power of spells
    BOOST_TEST((original(Expansion::wotlk, 45477, 0) == PowerShare{0, 0.1, 0.1}));   // Icy Touch
    BOOST_TEST((original(Expansion::classic, 26573, 0) == PowerShare{.spell = 0.042})); // Consecration, a tick
    BOOST_TEST((original(Expansion::wotlk, 8680, 0) == PowerShare{0, 0.1, 0.1}));    // Instant Poison: as the client says it
    // Eviscerate, Rip and Rupture: the points; the last ones added nothing to Rip and Rupture before 3.x.
    BOOST_TEST((original(Expansion::classic, 31016, 0, 5) == PowerShare{0, 0.15, 0.15}));
    BOOST_TEST((original(Expansion::wotlk, 48668, 0, 5) == PowerShare{0, 0.15, 0.15 + 0.04 * 5}));
    BOOST_TEST(original(Expansion::tbc, 27008, 0, 4).attack == 0.04);
    BOOST_TEST(original(Expansion::tbc, 27008, 0, 5).attack == 0.04);
    BOOST_TEST(original(Expansion::wotlk, 49800, 0, 5).attack == 0.05);
    BOOST_TEST(original(Expansion::tbc, 26867, 0, 5).attack == 0.03);
    BOOST_TEST(original(Expansion::wotlk, 48672, 0, 1).attack == 0.015);
    BOOST_TEST(original(Expansion::wotlk, 48672, 0, 5).attack == 0.0375);
    BOOST_TEST((original(Expansion::tbc, 4'000'000, 0) == PowerShare{})); // of no spell

    // In the database, whole; and changed like any other table.
    BOOST_TEST((original_rows(*db).value() == whole));
    BOOST_TEST(whole.at(static_cast<std::size_t>(Table::spell_power)).size() ==
               original_game(Expansion::classic).powers.size() + original_game(Expansion::tbc).powers.size() + original_game(Expansion::wotlk).powers.size());
    auto const set_share = [&](std::string const& row, std::string const& column, double value, Author const& by, How how = How::sets) {
        Cell const cell{"spell_power", row, column};
        BOOST_REQUIRE(makes_sense(cell, how, value));
        BOOST_REQUIRE(change(*db, cell, realm, how, value, by, 200).has_value());
    };
    set_share("1/42208/1", "spell_share", 0.5, mod);
    set_share("1/42208/1", "spell_share", 2, event, How::multiplies);
    set_share("1/42209/1", "*", 0, mod);
    set_share("1/27019/2", "attack_share_3", 0.25, mod);
    auto const heard = from_wire(to_wire(changes(*db).value(), realm));
    auto const now = game_of(whole, heard, every_realm, Expansion::tbc);
    BOOST_TEST((of(now, Expansion::tbc, 42208, 0) == PowerShare{.spell = 1}));
    BOOST_TEST((of(now, Expansion::tbc, 42209, 0) == PowerShare{}));
    BOOST_TEST((of(now, Expansion::tbc, 27019, 1, 3) == PowerShare{0, 0.4, 0.4}));
    BOOST_TEST((of(now, Expansion::tbc, 27019, 1, 2) == PowerShare{0, 0.15, 0.15}));
    BOOST_TEST((game_of(whole, heard, every_realm, Expansion::classic).powers == original_game(Expansion::classic).powers));
    BOOST_TEST(!makes_sense({"spell_power", "1/42208/1", "spell_share"}, How::sets, 11));
}

// What the weather is like: read from its text, a row for each area of each version, changed like any other table.
BOOST_AUTO_TEST_CASE(what_the_weather_is_like)
{
    using link::Expansion;
    auto const text = "# nothing\nclassic,tbc 12 2 20 15 20 12.5 # Elwynn Forest\nwotlk 12 3 0 0 0 100\n";
    auto const read = read_climates(text);
    BOOST_TEST_REQUIRE(read.has_value());
    BOOST_TEST((read->at(0) == Climates{{12, {.state = 2, .chances = {20, 15, 20, 12.5}}}}));
    BOOST_TEST((read->at(1) == read->at(0)));
    BOOST_TEST(read->at(2).at(12).chances.at(static_cast<std::size_t>(Season::winter)) == 100);
    for (std::string const wrong : {"tbc 12 2 20 15 20", "tbc 12 2 20 15 20 101", "tbc 12 2 20 15 20 -1", "tbc 12 2 20 15 20 5 5", "tbc 0 2 20 15 20 5", "retail 12 2 20 15 20 5",
             "tbc 12 2 20 15 20 5\n* 12 2 20 15 20 5"})
        BOOST_TEST(!read_climates(wrong).has_value(), wrong);

    auto const& classic = original_game(Expansion::classic).climates;
    auto const& tbc = original_game(Expansion::tbc).climates;
    auto const& wotlk = original_game(Expansion::wotlk).climates;
    BOOST_TEST((classic.size() == 37U && tbc.size() == 43U && wotlk.size() == 51U));
    BOOST_TEST((classic.at(12) == Climate{.state = 2, .chances = {20, 15, 20, 20}}));
    BOOST_TEST((tbc.at(3521) == Climate{.state = 87, .chances = {100, 100, 100, 100}}));
    BOOST_TEST((tbc.at(3648) == Climate{})); // The Dead Mire, in it
    BOOST_TEST((!classic.contains(3521) && !tbc.contains(4440) && wotlk.at(4440).state == 6U));

    auto const set_cell = [&](std::string const& row, std::string const& column, double value, Author const& by, How how = How::sets) {
        Cell const cell{"weather", row, column};
        BOOST_REQUIRE(makes_sense(cell, how, value));
        BOOST_REQUIRE(change(*db, cell, realm, how, value, by, 200).has_value());
    };
    set_cell("1/12", "winter", 60, admin);
    set_cell("1/12", "winter", 2, event, How::multiplies); // a hundred at most
    set_cell("1/3521", "*", 0, admin);
    for (auto const column : {"kind", "spring", "summer", "autumn"})
        set_cell("1/65535", column, 3, mod);
    auto now = game_of(whole, from_wire(to_wire(changes(*db).value(), realm)), every_realm, Expansion::tbc).climates;
    BOOST_TEST((now.at(12) == Climate{.state = 2, .chances = {20, 20, 20, 100}}));
    BOOST_TEST(!now.contains(3521));
    BOOST_TEST(!now.contains(65535)); // a value is missing
    set_cell("1/65535", "winter", 4.5, mod);
    now = game_of(whole, from_wire(to_wire(changes(*db).value(), realm)), every_realm, Expansion::tbc).climates;
    BOOST_TEST((now.at(65535) == Climate{.state = 3, .chances = {3, 3, 3, 4.5}}));
    BOOST_TEST((game_of(whole, changes(*db).value(), realm, Expansion::wotlk).climates == wotlk));
    BOOST_TEST(!makes_sense({"weather", "1/12", "winter"}, How::sets, 101));
}

// The flights: read from their texts, a row for each creature and each path of each version, changed like any other table.
BOOST_AUTO_TEST_CASE(how_the_taxis_fly)
{
    using link::Expansion;
    using gamedata::FlightJunction;
    using gamedata::FlightMount;
    auto const mounts = gamedata::read_flight_mounts("# nothing\n* 541 6852 0 # a gryphon\nwotlk 26899 23522 45.5\n");
    BOOST_TEST_REQUIRE(mounts.has_value());
    BOOST_TEST((mounts->at(0) == gamedata::FlightMounts{{541, {.display = 6852, .speed = 0}}}));
    BOOST_TEST((mounts->at(2).at(26899) == FlightMount{.display = 23522, .speed = 45.5}));
    for (std::string const wrong : {"tbc 541 6852", "tbc 541 0 30", "tbc 541 6852 51", "tbc 541 6852 -1", "tbc 541 6852 30 1", "tbc 0 6852 30", "retail 541 6852 30", "tbc 541 6852 30\n* 541 6852 30"})
        BOOST_TEST(!gamedata::read_flight_mounts(wrong).has_value(), wrong);
    auto const junctions = gamedata::read_flight_junctions("tbc,wotlk 12 16 2\n");
    BOOST_TEST_REQUIRE(junctions.has_value());
    BOOST_TEST((junctions->at(0).empty() && junctions->at(1) == gamedata::FlightJunctions{{12, {.from_start = 16, .from_end = 2}}}));
    for (std::string const wrong : {"tbc 12 16", "tbc 12 16 1001", "tbc 12 16 2 3", "tbc 0 16 2", "12 16 2", "tbc 12 1 1\ntbc 12 2 2"})
        BOOST_TEST(!gamedata::read_flight_junctions(wrong).has_value(), wrong);

    auto const& classic = original_game(Expansion::classic);
    auto const& tbc = original_game(Expansion::tbc);
    auto const& wotlk = original_game(Expansion::wotlk);
    BOOST_TEST(wotlk.rules.of(Rule::flight_speed) == 30);
    BOOST_TEST((classic.mounts.size() == 7U && tbc.mounts.size() == 28U && wotlk.mounts.size() == 61U));
    BOOST_TEST((classic.mounts.at(541) == FlightMount{.display = 6852, .speed = 0}));
    BOOST_TEST((wotlk.mounts.at(26899) == FlightMount{.display = 23522, .speed = 45}));
    BOOST_TEST((wotlk.mounts.at(28625).speed == 20 && !tbc.mounts.contains(28625)));
    BOOST_TEST((classic.junctions.size() == 182U && tbc.junctions.size() == 295U && wotlk.junctions.size() == 538U));
    BOOST_TEST((classic.junctions.at(13) == FlightJunction{.from_start = 5, .from_end = 1}));
    BOOST_TEST((wotlk.junctions.at(13) == FlightJunction{.from_start = 5, .from_end = 15}));

    Cell const cell{"flight_mount", "2/541", "speed"};
    BOOST_TEST(!makes_sense(cell, How::sets, 51));
    BOOST_REQUIRE(makes_sense(cell, How::sets, 50));
    BOOST_REQUIRE(change(*db, cell, realm, How::sets, 50, admin, 200).has_value());
    BOOST_REQUIRE(change(*db, {"flight_junction", "2/12", "*"}, realm, How::sets, 0, admin, 200).has_value());
    auto const now = game_of(whole, from_wire(to_wire(changes(*db).value(), realm)), every_realm, Expansion::wotlk);
    BOOST_TEST((now.mounts.at(541) == FlightMount{.display = 6852, .speed = 50}));
    BOOST_TEST((!now.junctions.contains(12) && now.junctions.size() + 1 == wotlk.junctions.size()));
}

// The ships: likewise. Their names are of the program, and no rule; one that a server adds has none.
BOOST_AUTO_TEST_CASE(which_ships_sail)
{
    using link::Expansion;
    auto const ships = gamedata::read_ship_kinds("# nothing\ntbc,wotlk 176231 292 30 1 3015 1  Ship (The Lady Mehley) # a remark\n");
    BOOST_TEST_REQUIRE(ships.has_value());
    gamedata::ShipKind const mehley{.path = 292, .speed = 30, .acceleration = 1, .display = 3015, .rocks = 1, .name = "Ship (The Lady Mehley)"};
    BOOST_TEST((ships->at(0).empty() && ships->at(1) == gamedata::ShipKinds{{176231, mehley}} && ships->at(1) == ships->at(2)));
    for (std::string const wrong : {"tbc 1 292 30 1 3015 1", "tbc 1 0 30 1 3015 1 A", "tbc 1 292 0 1 3015 1 A", "tbc 1 292 30 0 3015 1 A", "tbc 1 292 101 1 3015 1 A", "tbc 1 292 30 1 0 1 A", "tbc 0 292 30 1 3015 1 A",
             "retail 1 292 30 1 3015 1 A", "tbc 1 292 2.5 1 3015 1 A", "tbc 1 292 30 1 3015 1 A\ntbc 1 292 30 1 3015 1 B"})
        BOOST_TEST(!gamedata::read_ship_kinds(wrong).has_value(), wrong);

    auto const& wotlk = original_game(Expansion::wotlk);
    BOOST_TEST((original_game(Expansion::classic).ships.size() == 9U && original_game(Expansion::tbc).ships.size() == 10U && wotlk.ships.size() == 20U));
    BOOST_TEST((wotlk.ships.at(190536) == gamedata::ShipKind{.path = 965, .speed = 21, .acceleration = 1, .display = 7446, .rocks = 1, .name = "Ship, Icebreaker (Stormwind's Pride)"}));
    BOOST_TEST(wotlk.rules.of(Rule::sight_transport) == 300);

    Cell const cell{"ship", "2/176231", "speed"};
    BOOST_TEST(!makes_sense(cell, How::sets, 0));
    BOOST_TEST(!makes_sense(cell, How::sets, 101));
    BOOST_REQUIRE(change(*db, cell, realm, How::sets, 15, admin, 200).has_value());
    BOOST_REQUIRE(change(*db, {"ship", "2/190549", "*"}, realm, How::sets, 0, admin, 200).has_value());
    auto const now = game_of(whole, from_wire(to_wire(changes(*db).value(), realm)), every_realm, Expansion::wotlk);
    BOOST_TEST((now.ships.at(176231).speed == 15 && now.ships.at(176231).name == "Ship (The Lady Mehley)"));
    BOOST_TEST((!now.ships.contains(190549) && now.ships.size() + 1 == wotlk.ships.size()));
}

// What the places are worth to who discovers them: likewise.
BOOST_AUTO_TEST_CASE(what_the_places_are_worth)
{
    using link::Expansion;
    auto const table = [](Expansion version) -> rewards::ExploreTable const& { return original_game(version).explore; };
    BOOST_TEST((table(Expansion::classic).size() == 60U && table(Expansion::tbc).size() == 70U && table(Expansion::wotlk).size() == 80U));
    BOOST_TEST((table(Expansion::classic).at(60) == 660U && table(Expansion::tbc).at(60) == 955U && table(Expansion::tbc).at(70) == 1250U && table(Expansion::wotlk).at(80) == 2200U));
    auto const& rules = original_game(Expansion::classic).rules;
    BOOST_TEST((rules.of(Rule::xp_explore_above) == 5 && rules.of(Rule::xp_explore_below) == 5 && rules.of(Rule::xp_explore_loss) == 5 && rules.of(Rule::xp_explore_least) == 10));

    Cell const cell{"explore_experience", "2/80", "experience"};
    BOOST_TEST((!makes_sense(cell, How::sets, -1) && !makes_sense(cell, How::sets, 1.5)));
    BOOST_REQUIRE(change(*db, cell, realm, How::sets, 0, admin, 200).has_value());
    auto const now = game_of(whole, from_wire(to_wire(changes(*db).value(), realm)), every_realm, Expansion::wotlk);
    BOOST_TEST((now.explore.at(80) == 0U && now.explore.at(79) == 2200U));
}

// What a fear bears, how far a class dodges: likewise.
BOOST_AUTO_TEST_CASE(what_breaks_a_fear_and_how_far_a_class_dodges)
{
    using link::Expansion;
    auto const& wotlk = original_game(Expansion::wotlk);
    auto const borne = [&](int level) { return std::lround(combat::damage_borne(wotlk.breaks, static_cast<std::uint8_t>(level))); };
    BOOST_TEST((borne(1) == 30 && borne(18) == 165 && borne(59) == 1100 && borne(62) == 1700 && borne(80) == 3200 && borne(83) == 3200));
    BOOST_TEST(combat::damage_borne({}, 80) == 0);
    BOOST_TEST((wotlk.avoidance.size() == 10U && original_game(Expansion::tbc).avoidance.empty()));
    BOOST_TEST((gamedata::avoidance_of(wotlk.avoidance, 1) == gamedata::Avoidance{.dodge_most = 88.129021, .parry_most = 47.003525, .missed_most = 16, .slope = 0.956}));
    BOOST_TEST((gamedata::avoidance_of(wotlk.avoidance, 10) == gamedata::Avoidance{}));

    BOOST_REQUIRE(change(*db, {"control_break", "2/80", "damage"}, realm, How::sets, 5, admin, 200).has_value());
    BOOST_REQUIRE(change(*db, {"class_avoidance", "2/1", "missed_most"}, realm, How::sets, 20, admin, 200).has_value());
    auto const now = game_of(whole, from_wire(to_wire(changes(*db).value(), realm)), every_realm, Expansion::wotlk);
    BOOST_TEST((now.breaks.at(80) == 5U && now.breaks.at(70) == 2700U));
    BOOST_TEST((now.avoidance.at(1).missed_most == 20 && now.avoidance.at(2).missed_most == 16));
    BOOST_TEST((wotlk.bodies.at(59) == gamedata::Body{.radius = 0.722, .reach = original_game(Expansion::wotlk).bodies.at(59).reach} && original_game(Expansion::classic).bodies.at(59) == gamedata::Body{.radius = 0.722, .reach = 3}));
}

// What a realm is told makes there what it makes here, to the last bit; and nothing of the others.
BOOST_AUTO_TEST_CASE(what_a_realm_is_told)
{
    set(60, mod);
    set(70.1, admin);
    set(80.7, admin, 2);
    times(1.1, event);
    set(5, mod, 3, Rule::duel_countdown);
    BOOST_REQUIRE(change(*db, {"experience", "2/10", "experience"}, 2, How::sets, 1234, admin, 200).has_value());
    auto const changed = changes(*db).value();
    for (std::uint8_t of = 1; of <= 3; ++of)
    {
        auto const told = to_wire(changed, of);
        BOOST_TEST(told.realm == of);
        auto const heard = from_wire(told);
        BOOST_TEST(heard.size() == told.changes.size());
        BOOST_TEST((final_values(heard, every_realm) == final_values(changed, of)), "realm " << int{of});
        for (auto const& def : tables)
            BOOST_TEST((final_rows(def.table, whole, heard, every_realm) == final_rows(def.table, whole, changed, of)));
    }
    BOOST_TEST(to_wire(changed, 1).changes.size() == 3U);
    BOOST_TEST(to_wire({}, 1).changes.empty());
    // What this program does not know is as if it were not there.
    link::msg::RealmRules strange{.realm = 1, .changes = {{.table = "rule", .row = "no.such", .column = "value", .multiplies = false, .value = 0},
        {.table = "rule", .row = "duel.leave_distance", .column = "value", .multiplies = false, .value = ~std::uint64_t{0}}}}; // not a number
    BOOST_TEST(from_wire(strange).empty());
}

BOOST_AUTO_TEST_CASE(a_realm_that_is_deleted)
{
    set(60, admin);
    set(70, admin, 2);
    set(80, event, 2);
    BOOST_TEST(take_back(*db, std::int64_t{2}).value() == 2);
    BOOST_TEST(distance(2) == 60);
}

BOOST_AUTO_TEST_SUITE_END()
