// SPDX-License-Identifier: MIT
#include "gamedata/StatTables.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <span>
#include <string_view>

namespace cm::gamedata
{

namespace
{

using link::Expansion;

constexpr std::size_t classes = class_count - 1;
constexpr std::size_t gt_levels = 100;        // the client's tables have 100 levels for each class or rating
constexpr std::size_t gt_scalar_ratings = 32; // and its scalars 32 ratings for each class

// The dodge of a class: its base, and its dodge for a point of agility in proportion to its critical strikes for one. The
// client has them nowhere: they are what players and servers have worked out. In 2.4.3 a class whose proportion is 1 dodges
// exactly as it strikes (official characters: paladin 0.652, priest 3.183, shaman 1.675, mage 3.4575, warlock 2): its base is
// the client's own critical one.
struct DodgeRule
{
    double base = 0;
    double of_crit = 0;
};
constexpr DodgeRule dodges_as_it_strikes{0, 1.0};
constexpr std::array<DodgeRule, class_count> dodge_tbc{{{},
                                                        {0.7500, 1.1},
                                                        dodges_as_it_strikes,
                                                        {-5.4500, 1.6},
                                                        {-0.5900, 2.0},
                                                        dodges_as_it_strikes,
                                                        {},
                                                        dodges_as_it_strikes,
                                                        dodges_as_it_strikes,
                                                        dodges_as_it_strikes,
                                                        {},
                                                        {-1.8700, 1.7}}};
// 3.3.5a. Checked on official characters of 3.3 of every class, to some thousandths; those of 3.1 and 3.2 follow it too. A hunter's
// and a warlock's proportion was seen higher at the low levels: it goes in a line from the one seen there to that of the level 80.
struct AvoidanceRule
{
    double base = 0;
    double of_crit = 0; // at level 80, and at every level but for those two
    double dodge_most = 0;
    double parry_most = 0;
    double slope = 0;
};
constexpr std::array<AvoidanceRule, class_count> avoidance_wotlk{{{},
                                                                  {3.6640, 0.85, 88.129021, 47.003525, 0.9560},
                                                                  {3.4943, 1.00, 88.129021, 47.003525, 0.9560},
                                                                  {-4.0873, 1.11, 145.560408, 145.560408, 0.9880},
                                                                  {2.0957, 2.00, 145.560408, 145.560408, 0.9880},
                                                                  {3.4178, 1.00, 150.375940, 0, 0.9830},
                                                                  {3.6640, 0.85, 88.129021, 47.003525, 0.9560},
                                                                  {2.1080, 1.60, 145.560408, 145.560408, 0.9880},
                                                                  {3.6587, 1.00, 150.375940, 0, 0.9830},
                                                                  {2.4211, 0.97, 150.375940, 0, 0.9830},
                                                                  {},
                                                                  {5.6097, 2.00, 116.890707, 0, 0.9720}}};

struct Point
{
    double level = 0;
    double value = 0;
};
constexpr std::array hunter_of_crit{Point{1, 1.6}, Point{38, 1.318}, Point{80, 1.11}};
constexpr std::array warlock_of_crit{Point{11, 1.246}, Point{80, 0.97}};

double between(std::span<const Point> points, double level) noexcept
{
    if (level <= points.front().level)
        return points.front().value;
    for (std::size_t i = 1; i < points.size(); ++i)
        if (level <= points[i].level)
            return std::lerp(points[i - 1].value, points[i].value, (level - points[i - 1].level) / (points[i].level - points[i - 1].level));
    return points.back().value;
}

double dodge_of_crit(std::uint8_t class_id, std::uint8_t level) noexcept
{
    constexpr std::uint8_t hunter = 3;
    constexpr std::uint8_t warlock = 9;
    auto const at_most = class_id == hunter    ? between(hunter_of_crit, level)
                         : class_id == warlock ? between(warlock_of_crit, level)
                                               : avoidance_wotlk[class_id].of_crit;
    return at_most / 1.15;
}

// 1.12.1: no official character was seen whose sheet says these. They are the formulas players and servers have agreed on:
// agility for one percent at level 1 and at level 60, between them in a line; intellect for one percent of spell critical
// strikes, a line of the level; health a second as a line of the spirit; mana every two seconds, the same.
struct ClassicClass
{
    double crit_1 = 0;
    double crit_60 = 0;
    double dodge_1 = 0;
    double dodge_60 = 0;
    double dodge_base = 0;
    double spell_base = 0;
    double spell_0 = 0;
    double spell_level = 0;
    double health_spirit = 0;
    double health_base = 0;
    double mana_spirit = 0;
    double mana_base = 0;
};
constexpr std::array<ClassicClass, class_count> classic_classes{{
    {},
    {3.9, 20.0, 3.9, 20.0, 0.00, 0.00, 0.0, 10.0, 1.26, -22.6, 0.0, 0.0},     // warrior
    {4.6, 20.0, 4.6, 20.0, 0.75, 3.70, 14.77, 0.65, 0.25, 0.0, 0.2, 15.0},    // paladin
    {3.5, 53.0, 1.8, 26.5, 0.64, 0.00, 0.0, 10.0, 0.43, -5.5, 0.2, 15.0},     // hunter
    {2.2, 29.0, 1.1, 14.5, 0.00, 0.00, 0.0, 10.0, 0.84, -13.0, 0.0, 0.0},     // rogue
    {11.0, 20.0, 11.0, 20.0, 3.00, 2.97, 10.03, 0.82, 0.15, 1.4, 0.25, 12.5}, // priest
    {},
    {4.6, 20.0, 4.6, 20.0, 1.75, 3.54, 11.51, 0.80, 0.28, -3.6, 0.2, 17.0},   // shaman
    {12.9, 20.0, 12.9, 20.0, 3.25, 3.70, 14.77, 0.65, 0.11, 1.0, 0.25, 12.5}, // mage
    {8.4, 20.0, 8.4, 20.0, 2.00, 3.18, 11.30, 0.82, 0.12, 1.5, 0.2, 15.0},    // warlock
    {},
    {4.6, 20.0, 4.6, 20.0, 0.75, 3.33, 12.41, 0.79, 0.11, 1.0, 0.2, 15.0},    // druid
}};

// The health regained is 1.5 times the client's table every two seconds (four official characters of 2.4.1).
constexpr double health_regen_a_second = 0.75;

// The client's tables of one number a row, asked by its place.
enum class Gt : std::uint8_t
{
    melee_crit_base, // by class
    melee_crit,      // by class and level, as the next five
    spell_crit_base, // by class
    spell_crit,
    health_low,
    health_high,
    mana,
    ratings, // by rating and level: the points for one percent
    scalars, // by class and rating; 3.3.5a's
};
struct GtTable
{
    std::string_view name;
    std::size_t rows = 0;
    std::uint32_t first = 0; // the id of its first row
};
constexpr std::array<GtTable, 9> gt_tables{{
    {"dbc_gt_chance_to_melee_crit_base", classes},
    {"dbc_gt_chance_to_melee_crit", classes * gt_levels},
    {"dbc_gt_chance_to_spell_crit_base", classes},
    {"dbc_gt_chance_to_spell_crit", classes * gt_levels},
    {"dbc_gt_oct_regen_hp", classes * gt_levels},
    {"dbc_gt_regen_hp_per_spt", classes * gt_levels},
    {"dbc_gt_regen_mp_per_spt", classes * gt_levels},
    {"dbc_gt_combat_ratings", rating::armor_penetration * gt_levels}, // that of 3.3.5a goes on
    {"dbc_gt_oct_class_combat_rating_scalar", classes * gt_scalar_ratings, 1},
}};

template <Gt which>
struct GtRow
{
    std::uint32_t id = 0;
    float value = 0;

    static constexpr auto table() { return describe(gt_tables[static_cast<std::size_t>(which)].name, column<&GtRow::value>("Data")); }
};

// Reads them one after the other; after an error, nothing more.
class GtReader
{
public:
    explicit GtReader(ClientData& client) noexcept : m_client{client} {}

    // All its rows, there and finite. `more`: rows the last versions add.
    template <Gt which>
    std::vector<double> read(std::size_t more = 0)
    {
        auto const& [name, usual, first] = gt_tables[static_cast<std::size_t>(which)];
        auto const rows = usual + more;
        std::vector<double> out(rows);
        if (!m_error.empty())
            return out;
        auto const table = m_client.read<GtRow<which>>();
        if (!table)
        {
            m_error = table.error();
            return out;
        }
        for (std::size_t row = 0; row < rows; ++row)
        {
            auto const id = static_cast<std::uint32_t>(row) + first;
            auto const* const found = table->find(id);
            if (found == nullptr || !std::isfinite(found->value) || std::abs(found->value) > 1.0e6F)
            {
                m_error = std::format("{}: the row {} {}", name, id, found == nullptr ? "is not there" : "is not a number the game uses");
                return out;
            }
            out[row] = static_cast<double>(found->value);
        }
        return out;
    }
    [[nodiscard]] std::string const& error() const noexcept { return m_error; }

private:
    ClientData& m_client;
    std::string m_error;
};

} // namespace

std::uint8_t last_level(Expansion version) noexcept
{
    switch (version)
    {
    case Expansion::classic: return 60;
    case Expansion::tbc: return 70;
    case Expansion::wotlk: return 80;
    }
    return 60;
}

ClassLevel class_level(Expansion version, std::uint8_t class_id, std::uint8_t level, ClientRates const& rates) noexcept
{
    ClassLevel out;
    if (class_id >= class_count)
        return out;
    bool const wotlk = version >= Expansion::wotlk;
    out.melee_crit_base = rates.melee_crit_base * 100.0;
    out.melee_crit = rates.melee_crit * 100.0;
    if (wotlk)
    {
        auto const& rule = avoidance_wotlk[class_id];
        out.dodge_base = rule.base;
        out.dodge = out.melee_crit * dodge_of_crit(class_id, level);
        out.dodge_most = rule.dodge_most;
        out.parry_most = rule.parry_most;
        out.avoidance_slope = rule.slope;
    }
    else
    {
        auto const& rule = dodge_tbc[class_id];
        out.dodge_base = rule.of_crit == 1.0 ? out.melee_crit_base : rule.base;
        out.dodge = out.melee_crit * rule.of_crit;
    }
    out.spell_crit_base = rates.spell_crit_base * 100.0;
    out.spell_crit = rates.spell_crit * 100.0;
    out.health_regen_low = rates.health_low * health_regen_a_second;
    out.health_regen_high = rates.health_high * health_regen_a_second;
    out.mana_regen = rates.mana;
    for (std::size_t r = 0; r < rating::count; ++r)
        if (rates.ratings[r] > 0.0)
            out.ratings[r] = (wotlk ? rates.scalars[r] : 1.0) / rates.ratings[r];
    return out;
}

StatTables::StatTables(Expansion version) : m_version{version}, m_levels(class_count * last_level(version)) {}

StatTables StatTables::without_client(Expansion version)
{
    StatTables out{version};
    if (version == Expansion::classic)
        out.make_classic();
    return out;
}

cm::expected<StatTables, std::string> StatTables::read(ClientData& client)
{
    auto const version = client.version();
    if (version == Expansion::classic)
        return without_client(version); // it has none of these tables

    StatTables out{version};
    bool const scaled = version >= Expansion::wotlk;
    std::size_t const ratings = scaled ? rating::count : rating::armor_penetration;
    GtReader reader{client};
    auto const crit_base = reader.read<Gt::melee_crit_base>();
    auto const crit = reader.read<Gt::melee_crit>();
    auto const spell_base = reader.read<Gt::spell_crit_base>();
    auto const spell = reader.read<Gt::spell_crit>();
    auto const health_low = reader.read<Gt::health_low>();
    auto const health_high = reader.read<Gt::health_high>();
    auto const mana = reader.read<Gt::mana>();
    auto const cost = reader.read<Gt::ratings>(scaled ? gt_levels : 0);
    auto const scalars = scaled ? reader.read<Gt::scalars>() : std::vector<double>{};
    if (!reader.error().empty())
        return cm::unexpected(reader.error());

    for (std::size_t class_id = 1; class_id < class_count; ++class_id)
        for (std::size_t level = 1; level <= out.max_level(); ++level)
        {
            auto const row = (class_id - 1) * gt_levels + level - 1;
            ClientRates rates{.melee_crit_base = crit_base[class_id - 1],
                              .melee_crit = crit[row],
                              .spell_crit_base = spell_base[class_id - 1],
                              .spell_crit = spell[row],
                              .health_low = health_low[row],
                              .health_high = health_high[row],
                              .mana = mana[row],
                              .ratings = {},
                              .scalars = {}};
            for (std::size_t r = 0; r < ratings; ++r)
            {
                rates.ratings[r] = cost[r * gt_levels + level - 1];
                rates.scalars[r] = scaled ? scalars[(class_id - 1) * gt_scalar_ratings + r] : 1.0;
                if (!(rates.ratings[r] > 0.0))
                    return cm::unexpected(std::format("{}: the rating {} at level {} is worth nothing",
                                                      gt_tables[static_cast<std::size_t>(Gt::ratings)].name, r, level));
            }
            out.m_levels[out.index(class_id, level)] =
                class_level(version, static_cast<std::uint8_t>(class_id), static_cast<std::uint8_t>(level), rates);
        }
    out.m_known = true;
    return out;
}

void StatTables::make_classic()
{
    m_known = true;
    for (std::size_t class_id = 1; class_id < class_count; ++class_id)
    {
        auto const& rule = classic_classes[class_id];
        if (rule.crit_60 == 0.0)
            continue; // a class this version has not
        for (std::size_t level = 1; level <= max_level(); ++level)
        {
            auto const now = static_cast<double>(level);
            auto const line = [&](double first, double last) { return first * (60.0 - now) / 59.0 + last * (now - 1.0) / 59.0; };
            auto& out = m_levels[index(class_id, level)];
            out.melee_crit = 1.0 / line(rule.crit_1, rule.crit_60);
            out.dodge_base = rule.dodge_base;
            out.dodge = 1.0 / line(rule.dodge_1, rule.dodge_60);
            out.spell_crit_base = rule.spell_base;
            out.spell_crit = 1.0 / (rule.spell_0 + rule.spell_level * now);
            out.health_regen_base = rule.health_base;
            out.health_regen_low = out.health_regen_high = rule.health_spirit;
            out.mana_regen_base = rule.mana_base / 2.0;
            out.mana_regen = rule.mana_spirit / 2.0;
        }
    }
}

ClassLevel const& StatTables::at(std::uint8_t class_id, std::uint8_t level) const noexcept
{
    std::size_t const known = class_id < class_count ? class_id : 0; // the row of the class 0 is all 0
    return m_levels[index(known, std::clamp<std::size_t>(level, 1, max_level()))];
}

std::size_t StatTables::memory() const noexcept
{
    return m_levels.capacity() * sizeof(ClassLevel);
}

} // namespace cm::gamedata
