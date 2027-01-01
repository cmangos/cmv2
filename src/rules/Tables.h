// SPDX-License-Identifier: MIT
// The rules of the game that are tables: what a level takes, where a new character begins... Numbers alone, a row for each version of the game (0:
// 1.12.1, 1: 2.4.3, 2: 3.3.5a), race, class or level it is about: so that one of them is changed without the others.
//
// To add one: a line at the end here, its original in Game.cpp, and a version of the database of the realms that makes it (login/db). One whose
// original is empty is filled by whoever has it: until then, what it says is unknown.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cm::rules
{

enum class Table : std::uint8_t
{
    experience,
    class_level,
    race_bonus,
    start_place,
    start_stat,
    start_button,
    quest_experience, // what a quest gives, by its level and its difficulty, from 1 to 8
    quest_money,      // the same, in copper; its difficulty may be another
    spell_power,      // what the power of its caster adds to an effect of a spell, from 1 to 3 (game/combat/PowerShares.h)
    weather,          // what the weather of a place is like (rules/Climates.h)
    flight_mount,     // what the creatures that carry the players look like, and how fast they go (gamedata/Flights.h)
    flight_junction,  // where a flight of several paths leaves one for the next (the same)
    ship,             // the ships and the zeppelins that sail, their way, how fast they go (gamedata/Transports.h)
    explore_experience, // what a place is worth to who discovers it, by its level (game/rewards/Explore.h)
    spell_companion,  // what comes with a spell, a weariness most often, from 1 on in their order (game/spells/Companions.h)
    form_look,        // what a form makes of who has it, by its race; 0: of every other one (gamedata/Forms.h)
    form_colour,      // the same, by its gender and the colour of its hair or of its skin
    form_spell,       // the spells that go with a form, from 1 on in their order
    control_break,    // the damage that what holds somebody bears before it breaks, by its level (game/combat/Breaks.h)
    class_avoidance,  // 3.3.5a: how far a class goes in dodging, parrying and being missed (gamedata/Avoidance.h)
    body,             // how far around it a model goes, how far it strikes, at its size 1 (gamedata/Bodies.h)
};
inline constexpr std::size_t table_count = 21;

struct ColumnDef
{
    std::string_view name;
    double min = 0;
    double max = 0;
    bool real = false; // else a whole number
};

struct TableDef
{
    Table table{};
    std::string_view name;
    std::span<std::string_view const> keys; // whole numbers, the version first
    std::span<ColumnDef const> values;
};

namespace detail
{
inline constexpr double many = 0x7FFFFFFF;
inline constexpr double edge = 17066; // of the world: the clients load it there
inline constexpr std::array<std::string_view, 2> by_level{"game", "level"};
inline constexpr std::array<std::string_view, 3> by_class_level{"game", "class", "level"};
inline constexpr std::array<std::string_view, 2> by_class{"game", "class"};
inline constexpr std::array<std::string_view, 2> by_model{"game", "model"};
inline constexpr std::array<std::string_view, 2> by_race{"game", "race"};
inline constexpr std::array<std::string_view, 3> by_race_class{"game", "race", "class"};
inline constexpr std::array<std::string_view, 4> by_button{"game", "race", "class", "button"};
inline constexpr std::array<std::string_view, 3> by_difficulty{"game", "level", "difficulty"};
inline constexpr std::array<std::string_view, 3> by_effect{"game", "spell", "effect"};
inline constexpr std::array<std::string_view, 2> by_area{"game", "area"};
inline constexpr std::array<std::string_view, 2> by_creature{"game", "creature"};
inline constexpr std::array<std::string_view, 2> by_path{"game", "path"};
inline constexpr std::array<std::string_view, 2> by_ship{"game", "ship"};
inline constexpr std::array<std::string_view, 3> by_place{"game", "spell", "place"};
inline constexpr std::array<std::string_view, 3> by_form_race{"game", "form", "race"};
inline constexpr std::array<std::string_view, 5> by_form_colour{"game", "form", "race", "gender", "colour"};
inline constexpr std::array<std::string_view, 3> by_form_place{"game", "form", "place"};
inline constexpr std::array experience{ColumnDef{"experience", 1, many}};
inline constexpr std::array class_level{ColumnDef{"strength", 1, 10'000}, ColumnDef{"agility", 1, 10'000}, ColumnDef{"stamina", 1, 10'000}, ColumnDef{"intellect", 1, 10'000},
    ColumnDef{"spirit", 1, 10'000}, ColumnDef{"health", 1, 1'000'000}, ColumnDef{"mana", 0, 1'000'000}};
inline constexpr std::array race_bonus{ColumnDef{"strength", -10'000, 10'000}, ColumnDef{"agility", -10'000, 10'000}, ColumnDef{"stamina", -10'000, 10'000},
    ColumnDef{"intellect", -10'000, 10'000}, ColumnDef{"spirit", -10'000, 10'000}};
inline constexpr std::array start_place{ColumnDef{"start_level", 1, 80}, ColumnDef{"map", 0, 100'000}, ColumnDef{"zone", 0, 100'000}, ColumnDef{"x", -edge, edge, true},
    ColumnDef{"y", -edge, edge, true}, ColumnDef{"z", -edge, edge, true}, ColumnDef{"direction", -7, 7, true}, ColumnDef{"home_area", 0, 100'000}};
inline constexpr std::array start_stat{ColumnDef{"health", 1, 1'000'000}, ColumnDef{"mana", 0, 1'000'000}, ColumnDef{"experience", 0, 1'000'000}};
inline constexpr std::array start_button{ColumnDef{"is_item", 0, 1}, ColumnDef{"action", 1, 0xFFFFFF}};
inline constexpr std::array quest_experience{ColumnDef{"experience", 0, many}};
inline constexpr std::array quest_money{ColumnDef{"money", 0, many}};
// Of the attack power: without combo points, then what 1 to 5 of them add, then what the dice may add for each.
inline constexpr std::array spell_power{ColumnDef{"spell_share", 0, 10, true}, ColumnDef{"attack_share", 0, 10, true}, ColumnDef{"attack_share_1", 0, 10, true},
    ColumnDef{"attack_share_2", 0, 10, true}, ColumnDef{"attack_share_3", 0, 10, true}, ColumnDef{"attack_share_4", 0, 10, true}, ColumnDef{"attack_share_5", 0, 10, true},
    ColumnDef{"attack_dice", 0, 10, true}};
// The kind: a number of the clients' Weather table. The rest: of a hundred.
inline constexpr std::array weather{ColumnDef{"kind", 0, 0xFFFF}, ColumnDef{"spring", 0, 100, true}, ColumnDef{"summer", 0, 100, true}, ColumnDef{"autumn", 0, 100, true},
    ColumnDef{"winter", 0, 100, true}};
// The display: a number of the clients' CreatureDisplayInfo table. The speed: 0, that of the rule flight.speed; the clients go no faster than 50.
inline constexpr std::array flight_mount{ColumnDef{"display", 1, 0xFFFFFF}, ColumnDef{"speed", 0, 50, true}};
// How many points of the path are left out, at each end.
inline constexpr std::array flight_junction{ColumnDef{"from_start", 0, 1000}, ColumnDef{"from_end", 0, 1000}};
// Whole numbers: the clients are told no others, and keep what they were told of a ship in their cache. The path, the display, how the water rocks it: numbers of the clients' TaxiPathNode, GameObjectDisplayInfo and TransportPhysics tables.
inline constexpr std::array ship{ColumnDef{"path", 1, 0xFFFF}, ColumnDef{"speed", 1, 100}, ColumnDef{"acceleration", 1, 100}, ColumnDef{"display", 1, 0xFFFF}, ColumnDef{"rocks", 0, 0xFFFF}};
inline constexpr std::array explore_experience{ColumnDef{"experience", 0, 1'000'000}};
// When it comes: 0 before the spell, 1 after it, 2 after it when it is cast on oneself; 3: it does not come, the spell of the key is an aura that the client does
// not have, and this is it.
inline constexpr std::array spell_companion{ColumnDef{"companion", 1, 0xFFFFFF}, ColumnDef{"comes", 0, 3}};
// The displays: numbers of the clients' CreatureDisplayInfo table. Whose colour may make it another (form_colour): 0 nothing's, 1 its hair's, 2 its skin's.
inline constexpr std::array form_look{ColumnDef{"display", 1, 0xFFFFFF}, ColumnDef{"colour_of", 0, 2}};
inline constexpr std::array form_colour{ColumnDef{"display", 1, 0xFFFFFF}};
inline constexpr std::array form_spell{ColumnDef{"spell", 1, 0xFFFFFF}};
inline constexpr std::array control_break{ColumnDef{"damage", 0, 1'000'000}};
// Percents, but the slope. 0 for a most: no such limit.
inline constexpr std::array class_avoidance{ColumnDef{"dodge_most", 0, 1000, true}, ColumnDef{"parry_most", 0, 1000, true}, ColumnDef{"missed_most", 0, 1000, true}, ColumnDef{"slope", 0.01, 10, true}};
inline constexpr std::array body{ColumnDef{"radius", 0, 1000, true}, ColumnDef{"reach", 0, 1000, true}};
} // namespace detail

inline constexpr std::array<TableDef, table_count> tables{{
    {Table::experience, "experience", detail::by_level, detail::experience},
    {Table::class_level, "class_level", detail::by_class_level, detail::class_level},
    {Table::race_bonus, "race_bonus", detail::by_race, detail::race_bonus},
    {Table::start_place, "start_place", detail::by_race_class, detail::start_place},
    {Table::start_stat, "start_stat", detail::by_race_class, detail::start_stat},
    {Table::start_button, "start_button", detail::by_button, detail::start_button},
    {Table::quest_experience, "quest_experience", detail::by_difficulty, detail::quest_experience},
    {Table::quest_money, "quest_money", detail::by_difficulty, detail::quest_money},
    {Table::spell_power, "spell_power", detail::by_effect, detail::spell_power},
    {Table::weather, "weather", detail::by_area, detail::weather},
    {Table::flight_mount, "flight_mount", detail::by_creature, detail::flight_mount},
    {Table::flight_junction, "flight_junction", detail::by_path, detail::flight_junction},
    {Table::ship, "ship", detail::by_ship, detail::ship},
    {Table::explore_experience, "explore_experience", detail::by_level, detail::explore_experience},
    {Table::spell_companion, "spell_companion", detail::by_place, detail::spell_companion},
    {Table::form_look, "form_look", detail::by_form_race, detail::form_look},
    {Table::form_colour, "form_colour", detail::by_form_colour, detail::form_colour},
    {Table::form_spell, "form_spell", detail::by_form_place, detail::form_spell},
    {Table::control_break, "control_break", detail::by_level, detail::control_break},
    {Table::class_avoidance, "class_avoidance", detail::by_class, detail::class_avoidance},
    {Table::body, "body", detail::by_model, detail::body},
}};

inline constexpr std::size_t most_keys = 5;
using Key = std::array<std::int64_t, most_keys>; // the rest 0
using Rows = std::map<Key, std::vector<double>>; // the values in the order of the columns
using AllRows = std::array<Rows, table_count>;

[[nodiscard]] constexpr TableDef const& def_of(Table table) noexcept
{
    return tables[static_cast<std::size_t>(table)];
}
[[nodiscard]] TableDef const* find_table(std::string_view name) noexcept;
[[nodiscard]] std::string text_of(TableDef const& table, Key const& key); // "2/5/12"
[[nodiscard]] std::optional<Key> key_of(TableDef const& table, std::string_view text);
[[nodiscard]] bool fits(ColumnDef const& column, double value) noexcept;
[[nodiscard]] bool fits(TableDef const& table, std::vector<double> const& values) noexcept;

} // namespace cm::rules
