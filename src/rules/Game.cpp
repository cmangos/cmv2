// SPDX-License-Identifier: MIT
#include "rules/Game.h"

#include "gamedata/StatTables.h"

#include <array>
#include <cstdint>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace cm::rules::text // made by the build
{
extern const std::string_view base_attributes;
extern const std::string_view base_pools;
extern const std::string_view bodies;
extern const std::string_view class_avoidance;
extern const std::string_view companions;
extern const std::string_view control_breaks;
extern const std::string_view experience;
extern const std::string_view explore_experience;
extern const std::string_view flight_junctions;
extern const std::string_view flight_mounts;
extern const std::string_view form_colours;
extern const std::string_view form_looks;
extern const std::string_view form_spells;
extern const std::string_view power_shares;
extern const std::string_view ships;
extern const std::string_view start_bars;
extern const std::string_view start_places;
extern const std::string_view start_stats;
extern const std::string_view weather;
} // namespace cm::rules::text

namespace cm::rules
{

namespace
{

using link::Expansion;

constexpr std::array versions{Expansion::classic, Expansion::tbc, Expansion::wotlk};
constexpr std::uint8_t last_race = 11;
constexpr std::uint8_t last_class = 11;
constexpr bool exists(std::uint8_t which) noexcept { return which != 9; } // the ninth race: goblins, of no version here

// f(race, class): those a player may be, whether they go together or not: that is the client's to say.
template <class F>
void each_kind(F const& f)
{
    for (std::uint8_t race = 1; race <= last_race; ++race)
        for (std::uint8_t of_class = 1; of_class <= last_class; ++of_class)
            if (exists(race) && of_class != 10)
                f(race, of_class);
}

template <class T>
T whole(double value)
{
    return static_cast<T>(value);
}

gamedata::StartPlace place_of(std::vector<double> const& v)
{
    return {.level = whole<std::uint8_t>(v[0]), .map = whole<std::uint32_t>(v[1]), .zone = whole<std::uint32_t>(v[2]), .x = whole<float>(v[3]), .y = whole<float>(v[4]),
        .z = whole<float>(v[5]), .orientation = whole<float>(v[6]), .home = whole<std::uint32_t>(v[7])};
}

} // namespace

cm::expected<AllRows, std::string> originals()
{
    auto const places = gamedata::StartPlaces::parse(text::start_places);
    auto const stats = gamedata::StartStats::parse(text::start_stats);
    auto const bars = gamedata::StartBars::parse(text::start_bars);
    if (!places)
        return cm::unexpected("start_places: " + places.error());
    if (!stats)
        return cm::unexpected("start_stats: " + stats.error());
    if (!bars)
        return cm::unexpected("start_bars: " + bars.error());
    auto const powers = combat::read_power_shares(text::power_shares);
    if (!powers)
        return cm::unexpected("power_shares: " + powers.error());
    auto const climates = read_climates(text::weather);
    if (!climates)
        return cm::unexpected("weather: " + climates.error());
    auto const mounts = gamedata::read_flight_mounts(text::flight_mounts);
    if (!mounts)
        return cm::unexpected("flight_mounts: " + mounts.error());
    auto const junctions = gamedata::read_flight_junctions(text::flight_junctions);
    if (!junctions)
        return cm::unexpected("flight_junctions: " + junctions.error());
    auto const ships = gamedata::read_ship_kinds(text::ships);
    if (!ships)
        return cm::unexpected("ships: " + ships.error());
    auto const places_worth = rewards::read_explore_table(text::explore_experience);
    if (!places_worth)
        return cm::unexpected("explore_experience: " + places_worth.error());
    auto const companions = spells::read_companions(text::companions);
    if (!companions)
        return cm::unexpected("companions: " + companions.error());
    auto const forms = gamedata::read_forms({.looks = text::form_looks, .colours = text::form_colours, .spells = text::form_spells});
    if (!forms)
        return cm::unexpected(forms.error());
    auto const breaks = combat::read_break_table(text::control_breaks);
    if (!breaks)
        return cm::unexpected("control_breaks: " + breaks.error());
    auto const avoidance = gamedata::read_class_avoidance(text::class_avoidance);
    if (!avoidance)
        return cm::unexpected("class_avoidance: " + avoidance.error());
    auto const bodies = gamedata::read_bodies(text::bodies);
    if (!bodies)
        return cm::unexpected("bodies: " + bodies.error());
    AllRows out;
    auto const rows = [&](Table table) -> Rows& { return out.at(static_cast<std::size_t>(table)); };
    for (auto const version : versions)
    {
        std::int64_t const game = static_cast<int>(version);
        auto const base = gamedata::BaseStats::parse({.attributes = text::base_attributes, .pools = text::base_pools, .experience = text::experience}, version);
        if (!base)
            return cm::unexpected(base.error());
        for (std::uint8_t level = 1; base->experience(level) != 0; ++level)
            rows(Table::experience)[{game, level}] = {static_cast<double>(base->experience(level))};
        for (std::uint8_t of_class = 1; of_class <= last_class; ++of_class)
            for (std::uint8_t level = 1; level <= gamedata::last_level(version); ++level)
                if (auto const one = base->of_class(of_class, level))
                {
                    std::vector<double> values{one->attributes.begin(), one->attributes.end()};
                    values.push_back(one->health);
                    values.push_back(one->mana);
                    rows(Table::class_level)[{game, of_class, level}] = std::move(values);
                }
        for (std::uint8_t race = 1; race <= last_race; ++race)
            if (auto const more = base->of_race(race))
                rows(Table::race_bonus)[{game, race}] = {more->begin(), more->end()};
        powers->at(static_cast<std::size_t>(version)).each([&](std::uint32_t spell, std::size_t effect, combat::PowerShares::Row const& row) {
            std::vector<double> values{row.spell, row.attack};
            values.insert(values.end(), row.with_points.begin(), row.with_points.end());
            values.push_back(row.dice);
            rows(Table::spell_power)[{game, spell, static_cast<std::int64_t>(effect) + 1}] = std::move(values);
        });
        for (auto const& [area, one] : climates->at(static_cast<std::size_t>(version)))
        {
            std::vector<double> values{static_cast<double>(one.state)};
            values.insert(values.end(), one.chances.begin(), one.chances.end());
            rows(Table::weather)[{game, area}] = std::move(values);
        }
        for (auto const& [creature, one] : mounts->at(static_cast<std::size_t>(version)))
            rows(Table::flight_mount)[{game, creature}] = {static_cast<double>(one.display), one.speed};
        for (auto const& [path, one] : junctions->at(static_cast<std::size_t>(version)))
            rows(Table::flight_junction)[{game, path}] = {static_cast<double>(one.from_start), static_cast<double>(one.from_end)};
        for (auto const& [ship, one] : ships->at(static_cast<std::size_t>(version)))
            rows(Table::ship)[{game, ship}] = {static_cast<double>(one.path), static_cast<double>(one.speed), static_cast<double>(one.acceleration), static_cast<double>(one.display), static_cast<double>(one.rocks)};
        for (auto const& [level, worth] : places_worth->at(static_cast<std::size_t>(version)))
            rows(Table::explore_experience)[{game, level}] = {static_cast<double>(worth)};
        for (auto const& [spell, all_of_it] : companions->at(static_cast<std::size_t>(version)))
            for (std::int64_t place = 0; auto const& one : all_of_it)
                rows(Table::spell_companion)[{game, spell, ++place}] = {static_cast<double>(one.spell), static_cast<double>(one.when)};
        auto const& its_forms = forms->at(static_cast<std::size_t>(version));
        for (auto const& [of, one] : its_forms.looks)
            rows(Table::form_look)[{game, of.first, of.second}] = {static_cast<double>(one.display), static_cast<double>(one.colour_of)};
        for (auto const& [of, display] : its_forms.colours)
            rows(Table::form_colour)[{game, of[0], of[1], of[2], of[3]}] = {static_cast<double>(display)};
        for (auto const& [form, all_of_it] : its_forms.spells)
            for (std::int64_t place = 0; auto const spell : all_of_it)
                rows(Table::form_spell)[{game, form, ++place}] = {static_cast<double>(spell)};
        for (auto const& [level, damage] : breaks->at(static_cast<std::size_t>(version)))
            rows(Table::control_break)[{game, level}] = {static_cast<double>(damage)};
        for (auto const& [of_class, one] : avoidance->at(static_cast<std::size_t>(version)))
            rows(Table::class_avoidance)[{game, of_class}] = {one.dodge_most, one.parry_most, one.missed_most, one.slope};
        for (auto const& [model, one] : bodies->at(static_cast<std::size_t>(version)))
            rows(Table::body)[{game, model}] = {one.radius, one.reach};
        each_kind([&](std::uint8_t race, std::uint8_t of_class) {
            Key const key{game, race, of_class};
            if (auto const at = places->of(version, race, of_class))
                rows(Table::start_place)[key] = {static_cast<double>(at->level), static_cast<double>(at->map), static_cast<double>(at->zone), static_cast<double>(at->x), static_cast<double>(at->y),
                    static_cast<double>(at->z), static_cast<double>(at->orientation), static_cast<double>(at->home)};
            if (auto const one = stats->of(version, race, of_class))
                rows(Table::start_stat)[key] = {static_cast<double>(one->health), static_cast<double>(one->mana), static_cast<double>(one->next_level)};
            for (auto const& one : bars->of(version, race, of_class))
                rows(Table::start_button)[{game, race, of_class, one.button}] = {one.item ? 1.0 : 0.0, static_cast<double>(one.action)};
        });
    }
    return out;
}

Game game_of(AllRows const& originals, std::vector<Change> const& changed, std::int64_t realm, Expansion version)
{
    std::int64_t const game = static_cast<int>(version);
    // f(key, values) for the rows of this version.
    auto const each = [&](Table table, auto const& f) {
        for (auto const& [key, values] : final_rows(table, originals, changed, realm))
            if (key[0] == game && key[1] <= 0xFF && key[2] <= 0xFF && key[3] <= 0xFF && key[4] <= 0xFF)
                f(key, values);
    };
    Game out;
    out.rules = final_values(changed, realm);
    gamedata::BaseStats::Rows base;
    each(Table::experience, [&](Key const& key, std::vector<double> const& values) { base.experience.push_back({static_cast<std::uint8_t>(key[1]), whole<std::uint32_t>(values[0])}); });
    each(Table::class_level, [&](Key const& key, std::vector<double> const& values) {
        gamedata::BaseStat one;
        for (std::size_t i = 0; i < one.attributes.size(); ++i)
            one.attributes.at(i) = whole<std::uint16_t>(values[i]);
        one.health = whole<std::uint32_t>(values[5]);
        one.mana = whole<std::uint32_t>(values[6]);
        base.classes.push_back({static_cast<std::uint8_t>(key[1]), static_cast<std::uint8_t>(key[2]), one});
    });
    each(Table::race_bonus, [&](Key const& key, std::vector<double> const& values) {
        std::array<std::int16_t, 5> more{};
        for (std::size_t i = 0; i < more.size(); ++i)
            more.at(i) = whole<std::int16_t>(values[i]);
        base.races.push_back({static_cast<std::uint8_t>(key[1]), more});
    });
    out.base = gamedata::BaseStats::of_rows(base, version);
    each(Table::start_place, [&](Key const& key, std::vector<double> const& values) {
        out.places.add(version, static_cast<std::uint8_t>(key[1]), static_cast<std::uint8_t>(key[2]), place_of(values));
    });
    each(Table::start_stat, [&](Key const& key, std::vector<double> const& v) {
        out.stats.add(version, static_cast<std::uint8_t>(key[1]), static_cast<std::uint8_t>(key[2]),
            {.health = whole<std::uint32_t>(v[0]), .mana = whole<std::uint32_t>(v[1]), .next_level = whole<std::uint32_t>(v[2])});
    });
    each(Table::start_button, [&](Key const& key, std::vector<double> const& v) {
        out.bars.add(version, static_cast<std::uint8_t>(key[1]), static_cast<std::uint8_t>(key[2]),
            {.button = static_cast<std::uint8_t>(key[3]), .item = v[0] != 0, .action = whole<std::uint32_t>(v[1])});
    });
    each(Table::quest_experience, [&](Key const& key, std::vector<double> const& v) {
        out.quests.set_experience(static_cast<std::uint8_t>(key[1]), static_cast<std::uint8_t>(key[2]), whole<std::uint32_t>(v[0]));
    });
    each(Table::quest_money, [&](Key const& key, std::vector<double> const& v) {
        out.quests.set_money(static_cast<std::uint8_t>(key[1]), static_cast<std::uint8_t>(key[2]), whole<std::uint32_t>(v[0]));
    });
    each(Table::explore_experience, [&](Key const& key, std::vector<double> const& v) { out.explore[static_cast<std::uint32_t>(key[1])] = whole<std::uint32_t>(v[0]); });
    each(Table::form_look, [&](Key const& key, std::vector<double> const& v) {
        out.forms.looks[{static_cast<std::uint8_t>(key[1]), static_cast<std::uint8_t>(key[2])}] = {
            .display = whole<std::uint32_t>(v[0]), .colour_of = static_cast<gamedata::FormLook::ColourOf>(whole<std::uint8_t>(v[1]))};
    });
    each(Table::form_colour, [&](Key const& key, std::vector<double> const& v) {
        out.forms.colours[{static_cast<std::uint8_t>(key[1]), static_cast<std::uint8_t>(key[2]), static_cast<std::uint8_t>(key[3]), static_cast<std::uint8_t>(key[4])}] =
            whole<std::uint32_t>(v[0]);
    });
    each(Table::form_spell, [&](Key const& key, std::vector<double> const& v) { out.forms.spells[static_cast<std::uint8_t>(key[1])].push_back(whole<std::uint32_t>(v[0])); });
    each(Table::control_break, [&](Key const& key, std::vector<double> const& v) { out.breaks[static_cast<std::uint32_t>(key[1])] = whole<std::uint32_t>(v[0]); });
    each(Table::class_avoidance, [&](Key const& key, std::vector<double> const& v) {
        out.avoidance[static_cast<std::uint32_t>(key[1])] = {.dodge_most = v[0], .parry_most = v[1], .missed_most = v[2], .slope = v[3]};
    });
    for (auto const& [key, v] : final_rows(Table::body, originals, changed, realm))
        if (key[0] == game && key[1] <= 0xFFFFFFFF)
            out.bodies[static_cast<std::uint32_t>(key[1])] = {.radius = v[0], .reach = v[1]};
    for (auto const& [key, v] : final_rows(Table::spell_companion, originals, changed, realm))
        if (key[0] == game && key[1] <= 0xFFFFFFFF)
            out.companions[static_cast<std::uint32_t>(key[1])].push_back(
                {.spell = whole<std::uint32_t>(v[0]), .when = static_cast<spells::Companion::When>(whole<std::uint8_t>(v[1]))});
    for (auto const& [key, v] : final_rows(Table::spell_power, originals, changed, realm))
    {
        if (key[0] != game || key[1] > 0xFFFFFFFF || key[2] < 1)
            continue;
        combat::PowerShares::Row row{.spell = v[0], .attack = v[1], .dice = v[7]};
        for (std::size_t i = 0; i < row.with_points.size(); ++i)
            row.with_points.at(i) = v[2 + i];
        out.powers.set(static_cast<std::uint32_t>(key[1]), static_cast<std::size_t>(key[2]) - 1, row);
    }
    for (auto const& [key, v] : final_rows(Table::weather, originals, changed, realm))
        if (key[0] == game && key[1] <= 0xFFFFFFFF)
            out.climates[static_cast<std::uint32_t>(key[1])] = {.state = whole<std::uint32_t>(v[0]), .chances = {v[1], v[2], v[3], v[4]}};
    for (auto const& [key, v] : final_rows(Table::flight_mount, originals, changed, realm))
        if (key[0] == game && key[1] <= 0xFFFFFFFF)
            out.mounts[static_cast<std::uint32_t>(key[1])] = {.display = whole<std::uint32_t>(v[0]), .speed = v[1]};
    for (auto const& [key, v] : final_rows(Table::flight_junction, originals, changed, realm))
        if (key[0] == game && key[1] <= 0xFFFFFFFF)
            out.junctions[static_cast<std::uint32_t>(key[1])] = {.from_start = whole<std::uint32_t>(v[0]), .from_end = whole<std::uint32_t>(v[1])};
    static auto const named = gamedata::read_ship_kinds(text::ships); // a name is no number: it is no rule
    for (auto const& [key, v] : final_rows(Table::ship, originals, changed, realm))
        if (key[0] == game && key[1] > 0 && key[1] <= 0xFFFFFF)
        {
            auto const number = static_cast<std::uint32_t>(key[1]);
            auto& one = out.ships[number] = {.path = whole<std::uint32_t>(v[0]), .speed = whole<std::uint32_t>(v[1]), .acceleration = whole<std::uint32_t>(v[2]), .display = whole<std::uint32_t>(v[3]), .rocks = whole<std::uint32_t>(v[4]), .name = {}};
            if (named)
                if (auto const& ours = named->at(static_cast<std::size_t>(version)); ours.contains(number))
                    one.name = ours.at(number).name;
        }
    return out;
}

AllRows const& the_originals()
{
    static AllRows const all_of_them = [] {
        auto made = originals();
        if (!made) // ours, looked at by the tests
            throw std::logic_error("the original rules of the game: " + made.error());
        return std::move(*made);
    }();
    return all_of_them;
}

Game const& original_game(Expansion version)
{
    static std::array<Game, link::expansion_count> const games{game_of(the_originals(), {}, every_realm, Expansion::classic),
        game_of(the_originals(), {}, every_realm, Expansion::tbc), game_of(the_originals(), {}, every_realm, Expansion::wotlk)};
    return games.at(static_cast<std::size_t>(version));
}

std::optional<gamedata::StartPlace> start_place_of(
    std::vector<Change> const& changed, std::int64_t realm, Expansion version, std::uint8_t race, std::uint8_t class_id)
{
    auto const rows = final_rows(Table::start_place, the_originals(), changed, realm);
    auto const at = rows.find({static_cast<int>(version), race, class_id});
    return at == rows.end() ? std::nullopt : std::optional{place_of(at->second)};
}

} // namespace cm::rules
