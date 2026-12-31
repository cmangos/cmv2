// SPDX-License-Identifier: MIT
// The rules of the game in a database: how it works, not what is in the world. They are among the tables of the realms (login/db): this makes them,
// reads and writes them there.
//
//   rule         the original game, a row for each rule that is a number (Rules.h); then a table for each of Tables.h. Written by the program
//                alone, whole, at each version that has them otherwise: never change them by hand, it would be lost
//   rule_change  what somebody wants otherwise: which value of which row ("2/5/12": its keys) of which table, and who (an administrator, a mod, an
//                event). A row that is not in the original is there once all its values are given; the column "*" at 0 takes a row out. To take a mod
//                away, or to end an event, is to take its rows away: the original comes back by itself. An update never touches them.
//                For one realm, and gone with it, or for all of them (0)
//
// The final value is made from the original, in this order: the mods, the administrators, the events. In each, what is set, then what multiplies:
// an administrator sets 1.5, an event multiplies by 2, it is 3; the event ends, it is 1.5 again. Of two of a kind that set it, the last has it; all
// those that multiply do. Of the same author, what is for that realm takes the place of what is for all; the
// administrators are one author. At the end, the bounds of the rule.
//
// Who plays by them has the originals in the program, and is told what is changed of them for its realm (Wire.h): it opens no database.
#pragma once

#include "rules/Rules.h"
#include "rules/Tables.h"

#include <cm/bytes/Expected.h>
#include <cm/store/Connection.h>
#include <cm/store/Database.h>
#include <cm/store/Error.h>
#include <cm/store/Migrations.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace cm::rules
{

inline constexpr std::string_view change_table = "rule_change";

// Of the migrations of the database they are in, each in its own: first the rules, what is changed, and the tables there were then (to start_button);
// then, one by one, those that came later.
[[nodiscard]] std::vector<store::Operation> make_tables();
[[nodiscard]] store::Operation make_table(Table table);
// Its originals are those of the program, from now on: nothing is written when they were.
[[nodiscard]] cm::expected<void, store::Error> write_originals(store::Database& db, AllRows const& originals);

enum class Who : std::uint8_t // in the order they are applied
{
    mod,
    administrator,
    event,
};
enum class How : std::uint8_t
{
    sets,
    multiplies,
};
inline constexpr std::int64_t every_realm = 0;
inline constexpr double most_times = 1000;
[[nodiscard]] bool makes_sense(RuleDef const& rule, How how, double value) noexcept;

struct Author
{
    Who who = Who::administrator;
    std::string name; // of the mod, of the event, of the account
};

inline constexpr std::string_view rule_table = "rule"; // the name of the table of Rules.h, its rows by their names
inline constexpr std::string_view whole_row = "*";

struct Cell
{
    std::string table;
    std::string row;
    std::string column;

    friend bool operator==(Cell const&, Cell const&) = default;
};
[[nodiscard]] Cell cell_of(Rule rule);

struct Change
{
    Cell cell;
    std::int64_t realm = every_realm;
    How how = How::sets;
    double value = 0;
    Author by;
    std::int64_t at = 0;
};

[[nodiscard]] Rows final_rows(Table table, AllRows const& originals, std::vector<Change> const& changed, std::int64_t realm);
[[nodiscard]] Rules final_values(std::vector<Change> const& changed, std::int64_t realm); // in the order of changes()
// What counts for a realm, as if it were for all: who is given it knows of no other realm.
[[nodiscard]] std::vector<Change> changes_for(std::vector<Change> const& changed, std::int64_t realm);
[[nodiscard]] cm::expected<Rules, store::Error> read_rules(store::Database& db, std::int64_t realm);
[[nodiscard]] bool makes_sense(Cell const& cell, How how, double value);
[[nodiscard]] cm::expected<std::vector<Change>, store::Error> changes(store::Database& db); // by cell, in the order they are applied
[[nodiscard]] cm::expected<AllRows, store::Error> original_rows(store::Database& db);

// One value for each author and each realm: a second takes the place of the first. The caller looked whether it makes sense; what
// does not is read as if it were not there.
cm::expected<void, store::Error> change(store::Database& db, Cell const& cell, std::int64_t realm, How how, double value, Author const& by, std::int64_t now);
// How many it took away.
cm::expected<int, store::Error> take_back(store::Database& db, Cell const& cell, std::int64_t realm, Who who); // whatever their names, for that realm or for all
cm::expected<int, store::Error> take_back(store::Database& db, Author const& by);              // all it changed, everywhere
cm::expected<int, store::Error> take_back(store::Database& db, std::int64_t realm);             // all that is for that realm alone

} // namespace cm::rules
