// SPDX-License-Identifier: MIT
#include "web/gamedata/GameData.h"

#include "extract/manifest/Manifest.h"
#include "gamedata/ClientData.h"
#include "web/gamedata/SpellText.h"

#include <cm/paths/Paths.h>
#include <cm/store/Database.h>

#include <boost/json/array.hpp>
#include <boost/json/parse.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <format>
#include <fstream>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <system_error>
#include <utility>
#include <vector>

namespace cm::web
{

namespace fs = std::filesystem;
namespace json = boost::json;
namespace parts = cm::extract::parts;
using link::Expansion;
using Row = store::Statement const&;
using Refused = GameData::Refused;

namespace
{

constexpr std::array versions{Expansion::classic, Expansion::tbc, Expansion::wotlk};
constexpr std::size_t max_text = 64;        // looked for
constexpr std::size_t max_index = 8U << 20U; // of the list of the maps
constexpr std::int64_t effect_makes_item = 24;

cm::unexpected<Refused> no(std::string code, std::string message)
{
    return cm::unexpected(Refused{std::move(code), std::move(message)});
}

// --- The question ------------------------------------------------------------------------------------------------------------------

std::string_view text_in(json::object const& from, std::string_view name) noexcept
{
    auto const* const value = from.if_contains(name);
    return value != nullptr && value->is_string() ? std::string_view{value->get_string()} : std::string_view{};
}
std::int64_t number_in(json::object const& from, std::string_view name) noexcept
{
    auto const* const value = from.if_contains(name);
    return value != nullptr && value->is_int64() ? value->get_int64() : 0;
}

// Anything, as a part of a LIKE pattern, '!' being its escape.
std::string pattern_of(std::string_view text)
{
    std::string out = "%";
    for (char const c : text)
    {
        if (c == '%' || c == '_' || c == '!')
            out += '!';
        out += c;
    }
    return out + "%";
}

// The number it may be: "133".
std::int64_t id_of(std::string_view text) noexcept
{
    if (text.empty() || text.size() > 10 || !std::ranges::all_of(text, [](char c) { return c >= '0' && c <= '9'; }))
        return -1;
    std::int64_t out = 0;
    for (char const c : text)
        out = out * 10 + (c - '0');
    return out;
}

// --- What the client says -----------------------------------------------------------------------------------------------------------

// "Interface\Icons\Spell_Fire_Fire" is the picture spell_fire_fire, as cm_extract names it.
json::value icon_of(std::string_view texture)
{
    auto const from = texture.find_last_of("\\/");
    if (from != std::string_view::npos)
        texture.remove_prefix(from + 1);
    if (texture.empty())
        return nullptr;
    std::string out;
    for (char const c : texture)
    {
        bool const kept = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
        out += c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : kept ? c : '_';
    }
    return json::value(out);
}

// "Creature\Wolf\Wolf.mdx": Wolf.
std::string model_name(std::string_view path)
{
    path.remove_prefix(path.find_last_of("\\/") + 1); // npos + 1: 0
    return std::string{path.substr(0, path.find_last_of('.'))};
}

// client.db for one version and one language. The first thing that goes wrong is kept, and nothing is read after it: looked at once,
// at the end.
class Client
{
public:
    static cm::expected<Client, std::string> open(fs::path const& root, Expansion version, std::string_view language)
    {
        std::vector<std::string> locales;
        {
            // It says what is wrong with the files, and what to type.
            auto const checked = gamedata::ClientData::open(root, version);
            if (!checked)
                return cm::unexpected(checked.error());
            locales.assign(checked->languages().begin(), checked->languages().end());
        }
        auto const wanted = std::ranges::find_if(locales, [&](std::string const& one) { return language.size() == 2 && one.starts_with(language); });
        auto db = store::Database::open(root / cm::paths::from_utf8(parts::database.place), {.create = false, .read_only = true});
        if (!db)
            return cm::unexpected(store::describe(db.error()));
        return Client{std::move(*db), version, wanted == locales.end() ? locales.front() : *wanted};
    }

    [[nodiscard]] Expansion version() const noexcept { return m_version; }
    [[nodiscard]] std::string const& locale() const noexcept { return m_locale; }
    // What went wrong; empty: nothing.
    [[nodiscard]] std::string why() const { return m_error ? store::describe(*m_error) : std::string{}; }

    // The tables of a question, "{spell} s" and "{spell+} l" for its texts, of this version and in this language: each becomes a
    // small query of its own.
    template <class Each, class... Args>
    void rows(std::string_view sql, Each&& each, Args const&... args)
    {
        if (m_error)
            return;
        auto found = m_db.query(of_version(sql), args...);
        while (found)
        {
            auto const there = found->next();
            if (!there)
                m_error = there.error();
            if (!there || !*there)
                return;
            each(std::as_const(*found));
        }
        m_error = found.error();
    }
    template <class... Args>
    std::int64_t number(std::string_view sql, Args const&... args)
    {
        std::int64_t out = 0;
        rows(sql, [&](Row row) { out = row.int64(0); }, args...);
        return out;
    }

private:
    Client(store::Database db, Expansion version, std::string locale) : m_db(std::move(db)), m_version(version), m_locale(std::move(locale)) {}

    [[nodiscard]] std::string of_version(std::string_view sql) const
    {
        auto const mask = std::int64_t{1} << static_cast<unsigned>(m_version);
        std::string out;
        while (true)
        {
            auto const open = sql.find('{');
            out += sql.substr(0, open);
            if (open == std::string_view::npos)
                return out;
            auto const close = sql.find('}', open);
            auto name = sql.substr(open + 1, close - open - 1);
            sql.remove_prefix(close + 1);
            // The locale is one the database gave; letters all the same, for it is written in the question.
            if (name.ends_with('+'))
                out += std::format("(SELECT * FROM dbc_{}_locale WHERE expansion_mask = {} AND locale = '{}')", name.substr(0, name.size() - 1), mask,
                    std::ranges::all_of(m_locale, [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }) ? m_locale : "enUS");
            else
                out += std::format("(SELECT * FROM dbc_{} WHERE expansion_mask = {})", name, mask);
        }
    }

    store::Database m_db;
    Expansion m_version;
    std::string m_locale;
    std::optional<store::Error> m_error;
};

// --- The lists ---------------------------------------------------------------------------------------------------------------------

struct Filter
{
    std::string_view name;
    std::string_view where;
};
struct Kind
{
    std::string_view name;
    std::string_view table; // counted for the tabs
    std::string_view from;  // the rows are "x", with their id and their name: x.id, x.name
    std::string_view columns;
    std::span<const Filter> filters;
    json::object (*row)(Row row);
};

constexpr std::array<Filter, 2> spell_filters{{
    {"class", "x.id IN (SELECT a.Spell FROM {skill_line_ability} a JOIN {skill_line} k ON k.ID = a.SkillLine WHERE k.CategoryID = 7)"},
    {"trade", "x.id IN (SELECT a.Spell FROM {skill_line_ability} a JOIN {skill_line} k ON k.ID = a.SkillLine WHERE k.CategoryID IN (9, 11))"},
}};
constexpr std::array<Filter, 4> item_filters{{{"weapons", "x.class = 2"}, {"armor", "x.class = 4"}, {"bags", "x.class IN (1, 11)"}, {"gems", "x.class = 3"}}};
constexpr std::array<Filter, 2> creature_filters{{{"people", "x.worn <> 0"}, {"others", "x.worn = 0"}}};
constexpr std::array<Filter, 2> zone_filters{{{"zones", "x.parent = 0 AND x.type = 0"}, {"dungeons", "x.parent = 0 AND x.type IN (1, 2)"}}};
constexpr std::array<Filter, 1> faction_filters{{{"reputation", "x.place >= 0"}}};

constexpr std::array<Kind, 5> kinds{{
    {"spells", "spell",
        "(SELECT s.ID AS id, l.Name_lang AS name, l.NameSubtext_lang AS rank, s.SpellIconID AS icon FROM {spell} s JOIN {spell+} l ON l.ID = s.ID) x",
        "x.id, x.name, x.rank, (SELECT TextureFilename FROM {spell_icon} i WHERE i.ID = x.icon)", spell_filters,
        [](Row row) { return json::object{{"id", row.int64(0)}, {"name", row.text_view(1)}, {"rank", row.text_view(2)}, {"icon", icon_of(row.text_view(3))}}; }},
    // An item has no name here: it is found by what makes it, or by its set.
    {"items", "item",
        "(SELECT t.ID AS id, '' AS name, t.ClassID AS class, t.SubclassID AS subclass, t.InventoryType AS slot, t.DisplayInfoID AS look FROM {item} t) x",
        "x.id, x.class, x.slot, (SELECT InventoryIcon_0 FROM {item_display_info} d WHERE d.ID = x.look), "
        "(SELECT ClassName_lang FROM {item_class+} c WHERE c.ID = x.class), "
        "(SELECT CASE WHEN VerboseName_lang <> '' THEN VerboseName_lang ELSE DisplayName_lang END FROM {item_sub_class} u JOIN {item_sub_class+} v "
        "ON v.ID = u.ID WHERE u.ClassID = x.class AND u.SubClassID = x.subclass)",
        item_filters,
        [](Row row) {
            return json::object{{"id", row.int64(0)}, {"class", row.int64(1)}, {"slot", row.int64(2)}, {"icon", icon_of(row.text_view(3))},
                {"class_name", row.text_view(4)}, {"sort", row.text_view(5)}};
        }},
    {"creatures", "creature_display_info",
        "(SELECT d.ID AS id, m.ModelName AS name, d.ExtendedDisplayInfoID AS worn, d.TextureVariation_0 AS skin FROM {creature_display_info} d "
        "JOIN {creature_model_data} m ON m.ID = d.ModelID) x",
        "x.id, x.name, x.skin, (SELECT r.Name_lang FROM {creature_display_info_extra} e JOIN {chr_races+} r ON r.ID = e.DisplayRaceID WHERE e.ID = x.worn), "
        "(SELECT e.DisplaySexID FROM {creature_display_info_extra} e WHERE e.ID = x.worn)",
        creature_filters,
        [](Row row) {
            json::object out{{"id", row.int64(0)}, {"name", model_name(row.text_view(1))}, {"skin", row.text_view(2)}};
            if (!row.is_null(3))
            {
                out["race"] = row.text_view(3);
                out["sex"] = row.int64(4);
            }
            return out;
        }},
    {"zones", "area_table",
        "(SELECT a.ID AS id, l.AreaName_lang AS name, a.ParentAreaID AS parent, a.ContinentID AS map, coalesce(m.InstanceType, 0) AS type "
        "FROM {area_table} a JOIN {area_table+} l ON l.ID = a.ID LEFT JOIN {map} m ON m.ID = a.ContinentID) x",
        "x.id, x.name, x.type, (SELECT MapName_lang FROM {map+} w WHERE w.ID = x.map), (SELECT AreaName_lang FROM {area_table+} p WHERE p.ID = x.parent), "
        "(SELECT count(*) FROM {area_table} c WHERE c.ParentAreaID = x.id)",
        zone_filters,
        [](Row row) {
            json::object out{{"id", row.int64(0)}, {"name", row.text_view(1)}, {"type", row.int64(2)}, {"map", row.text_view(3)}, {"places", row.int64(5)}};
            if (!row.is_null(4))
                out["parent"] = row.text_view(4);
            return out;
        }},
    {"factions", "faction",
        "(SELECT f.ID AS id, l.Name_lang AS name, f.ReputationIndex AS place, f.ParentFactionID AS parent FROM {faction} f JOIN {faction+} l ON l.ID = f.ID) x",
        "x.id, x.name, x.place, (SELECT Name_lang FROM {faction+} p WHERE p.ID = x.parent)", faction_filters,
        [](Row row) {
            json::object out{{"id", row.int64(0)}, {"name", row.text_view(1)}, {"reputation", row.int64(2) >= 0}};
            if (!row.is_null(3))
                out["parent"] = row.text_view(3);
            return out;
        }},
}};

Kind const* find_kind(std::string_view name) noexcept
{
    auto const found = std::ranges::find(kinds, name, &Kind::name);
    return found == kinds.end() ? nullptr : &*found;
}

cm::expected<json::object, Refused> list(Client& client, Kind const& kind, json::object const& question)
{
    auto const text = text_in(question, "text");
    auto const only = text_in(question, "only");
    auto const offset = number_in(question, "offset");
    if (text.size() > max_text || offset < 0)
        return no("bad_request", "a shorter text, and a page that exists");
    // What is typed: ?1 a pattern, ?2 the number it may be, ?3 the text. All three are always in the question.
    std::string where = "(?1 = '%%' OR x.id = ?2 OR x.name LIKE ?1 ESCAPE '!' OR ?3 IS NULL)";
    if (kind.name == "items")
    {
        // Those of the sets one column after the other: each is looked at once, not once for each item.
        where = std::format("(?1 = '%%' OR x.id = ?2 OR ?3 IS NULL OR x.id IN (SELECT s.EffectItemType_0 FROM {{spell}} s JOIN {{spell+}} l ON l.ID = s.ID "
                            "WHERE s.Effect_0 = {} AND l.Name_lang LIKE ?1 ESCAPE '!'",
            effect_makes_item);
        for (int i = 0; i < 10; ++i)
            where += std::format(" UNION ALL SELECT z.ItemID_{} FROM {{item_set}} z JOIN {{item_set+}} y ON y.ID = z.ID WHERE y.Name_lang LIKE ?1 ESCAPE '!'", i);
        where += "))";
    }
    if (!only.empty())
    {
        auto const filter = std::ranges::find(kind.filters, only, &Filter::name);
        if (filter == kind.filters.end())
            return no("bad_request", "no such choice");
        where += std::format(" AND {}", filter->where);
    }
    auto const pattern = pattern_of(text);
    auto const id = id_of(text);
    json::array rows;
    auto const total = client.number(std::format("SELECT count(*) FROM {} WHERE {}", kind.from, where), std::string_view{pattern}, id, text);
    client.rows(std::format("SELECT {} FROM {} WHERE {} ORDER BY CASE WHEN ?1 = '%%' OR x.id = ?2 THEN 0 WHEN lower(x.name) = lower(?3) THEN 1 "
                            "WHEN x.name LIKE substr(?1, 2) ESCAPE '!' THEN 2 ELSE 3 END, CASE WHEN ?1 = '%%' THEN '' ELSE x.name END, x.id LIMIT {} OFFSET {}",
                    kind.columns, kind.from, where, GameData::rows_at_once, offset),
        [&](Row row) { rows.push_back(kind.row(row)); }, std::string_view{pattern}, id, text);
    return json::object{{"total", total}, {"rows", std::move(rows)}};
}

// --- A spell -----------------------------------------------------------------------------------------------------------------------

constexpr std::string_view of_numbers =
    "SELECT s.EffectBasePoints_0, s.EffectBasePoints_1, s.EffectBasePoints_2, s.EffectDieSides_0, s.EffectDieSides_1, s.EffectDieSides_2, "
    "s.EffectBaseDice_0, s.EffectBaseDice_1, s.EffectBaseDice_2, s.EffectAuraPeriod_0, s.EffectAuraPeriod_1, s.EffectAuraPeriod_2, "
    "(SELECT Radius FROM {spell_radius} r WHERE r.ID = s.EffectRadiusIndex_0), (SELECT Radius FROM {spell_radius} r WHERE r.ID = s.EffectRadiusIndex_1), "
    "(SELECT Radius FROM {spell_radius} r WHERE r.ID = s.EffectRadiusIndex_2), "
    "s.EffectChainTargets_0, s.EffectChainTargets_1, s.EffectChainTargets_2, s.EffectMiscValue_0, s.EffectMiscValue_1, s.EffectMiscValue_2, "
    "s.EffectPointsPerCombo_0, s.EffectPointsPerCombo_1, s.EffectPointsPerCombo_2, s.EffectAmplitude_0, s.EffectAmplitude_1, s.EffectAmplitude_2, "
    "s.EffectChainAmplitude_0, s.EffectChainAmplitude_1, s.EffectChainAmplitude_2, "
    "(SELECT Duration FROM {spell_duration} d WHERE d.ID = s.DurationIndex), (SELECT RangeMax_0 FROM {spell_range} g WHERE g.ID = s.RangeIndex), "
    "s.ProcCharges, s.ProcChance, s.CumulativeAura, s.MaxTargets, s.MaxTargetLevel FROM {spell} s WHERE s.ID = ?";

std::optional<SpellNumbers> numbers_of(Client& client, std::int64_t id)
{
    std::optional<SpellNumbers> out;
    client.rows(of_numbers, [&](Row row) {
        auto& to = out.emplace();
        for (int i = 0; i < 3; ++i)
        {
            auto& effect = to.effects[static_cast<std::size_t>(i)];
            auto const sides = row.int64(3 + i);
            // 3.3.5a no longer says how many dice: one, when it has sides.
            auto const dice = row.optional_int64(6 + i).value_or(sides != 0 ? 1 : 0);
            effect.min = static_cast<double>(row.int64(i) + dice);
            effect.max = static_cast<double>(row.int64(i) + std::max(dice, sides));
            effect.period_ms = row.int64(9 + i);
            effect.radius = row.real(12 + i);
            effect.targets = row.int64(15 + i);
            effect.misc = row.int64(18 + i);
            effect.per_combo = row.real(21 + i);
            effect.amplitude = row.real(24 + i);
            effect.chain_amplitude = row.real(27 + i);
        }
        to.duration_ms = row.int64(30);
        to.range = row.real(31);
        to.charges = row.int64(32);
        to.chance = row.int64(33);
        to.stack = row.int64(34);
        to.max_targets = row.int64(35);
        to.max_target_level = row.int64(36);
    }, id);
    return out;
}

constexpr std::string_view spell_link =
    "SELECT s.ID, l.Name_lang, l.NameSubtext_lang, (SELECT TextureFilename FROM {spell_icon} i WHERE i.ID = s.SpellIconID) FROM {spell} s "
    "JOIN {spell+} l ON l.ID = s.ID WHERE ";
json::object spell_link_of(Row row)
{
    return {{"id", row.int64(0)}, {"name", row.text_view(1)}, {"rank", row.text_view(2)}, {"icon", icon_of(row.text_view(3))}};
}
json::value spell_named(Client& client, std::int64_t id)
{
    json::value out = nullptr;
    if (id > 0)
        client.rows(std::string{spell_link} + "s.ID = ?", [&](Row row) { out = spell_link_of(row); }, id);
    return out;
}
// What an item is, as far as the client says: its number and its picture. In 1.12.1, the number alone.
json::object item_link(Client& client, std::int64_t id)
{
    json::object out{{"id", id}, {"icon", nullptr}};
    client.rows("SELECT d.InventoryIcon_0 FROM {item} t JOIN {item_display_info} d ON d.ID = t.DisplayInfoID WHERE t.ID = ?",
        [&](Row row) { out["icon"] = icon_of(row.text_view(0)); }, id);
    return out;
}

json::value spell(Client& client, std::int64_t id)
{
    json::object out;
    std::string name;
    std::string text;
    std::string aura_text;
    std::int64_t family = 0;
    std::array<std::int64_t, 3> made{};
    std::array<std::int64_t, 3> triggered{};
    std::vector<std::pair<std::int64_t, std::int64_t>> reagents;
    std::vector<std::int64_t> tools;
    client.rows("SELECT s.ID, l.Name_lang, l.NameSubtext_lang, l.Description_lang, l.AuraDescription_lang, "
                "(SELECT TextureFilename FROM {spell_icon} i WHERE i.ID = s.SpellIconID), s.School, s.SchoolMask, s.PowerType, s.ManaCost, s.ManaCostPct, "
                "(SELECT Base FROM {spell_cast_times} c WHERE c.ID = s.CastingTimeIndex), s.RecoveryTime, s.CategoryRecoveryTime, "
                "(SELECT RangeMin_0 FROM {spell_range} g WHERE g.ID = s.RangeIndex), (SELECT RangeMax_0 FROM {spell_range} g WHERE g.ID = s.RangeIndex), "
                "(SELECT Duration FROM {spell_duration} d WHERE d.ID = s.DurationIndex), "
                "(SELECT Name_lang FROM {spell_dispel_type+} p WHERE p.ID = s.DispelType AND s.DispelType > 0), "
                "(SELECT StateName_lang FROM {spell_mechanic+} m WHERE m.ID = s.Mechanic), s.SpellLevel, s.SpellClassSet, "
                "(SELECT Name_lang FROM {spell_focus_object+} f WHERE f.ID = s.RequiresSpellFocus), "
                "s.Effect_0, s.Effect_1, s.Effect_2, s.EffectAura_0, s.EffectAura_1, s.EffectAura_2, s.ImplicitTargetA_0, s.ImplicitTargetA_1, s.ImplicitTargetA_2, "
                "s.EffectItemType_0, s.EffectItemType_1, s.EffectItemType_2, s.EffectTriggerSpell_0, s.EffectTriggerSpell_1, s.EffectTriggerSpell_2, "
                "s.EffectMiscValue_0, s.EffectMiscValue_1, s.EffectMiscValue_2, "
                "s.Reagent_0, s.Reagent_1, s.Reagent_2, s.Reagent_3, s.Reagent_4, s.Reagent_5, s.Reagent_6, s.Reagent_7, "
                "s.ReagentCount_0, s.ReagentCount_1, s.ReagentCount_2, s.ReagentCount_3, s.ReagentCount_4, s.ReagentCount_5, s.ReagentCount_6, s.ReagentCount_7, "
                "s.Totem_0, s.Totem_1, s.CumulativeAura, s.ProcChance, s.ProcCharges "
                "FROM {spell} s JOIN {spell+} l ON l.ID = s.ID WHERE s.ID = ?",
        [&](Row row) {
            name = row.text(1);
            text = row.text(3);
            aura_text = row.text(4);
            family = row.int64(20);
            // 1.12.1 has a number, the others a mask.
            auto const school = row.optional_int64(7).value_or(std::int64_t{1} << std::clamp(row.int64(6), std::int64_t{0}, std::int64_t{6}));
            out = {{"id", row.int64(0)}, {"name", name}, {"rank", row.text_view(2)}, {"icon", icon_of(row.text_view(5))}, {"school", school},
                {"power", row.int64(8)}, {"cost", row.int64(9)}, {"cost_percent", row.int64(10)}, {"cast_ms", row.int64(11)},
                {"cooldown_ms", std::max(row.int64(12), row.int64(13))}, {"range_min", row.real(14)}, {"range", row.real(15)},
                {"duration_ms", row.int64(16)}, {"dispel", row.text_view(17)}, {"mechanic", row.text_view(18)}, {"level", row.int64(19)},
                {"near", row.text_view(21)}, {"stack", row.int64(58)}, {"chance", row.int64(59)}, {"charges", row.int64(60)}};
            json::array effects;
            for (int i = 0; i < 3; ++i)
            {
                auto const at = static_cast<std::size_t>(i);
                made[at] = row.int64(22 + i) == effect_makes_item ? row.int64(31 + i) : 0;
                triggered[at] = row.int64(34 + i);
                effects.push_back(json::object{{"effect", row.int64(22 + i)}, {"aura", row.int64(25 + i)}, {"target", row.int64(28 + i)}, {"misc", row.int64(37 + i)}});
            }
            out["effects"] = std::move(effects);
            for (int i = 0; i < 8; ++i)
                if (row.int64(40 + i) > 0)
                    reagents.emplace_back(row.int64(40 + i), row.int64(48 + i));
            for (int i = 0; i < 2; ++i)
                if (row.int64(56 + i) > 0)
                    tools.push_back(row.int64(56 + i));
        },
        id);
    if (out.empty())
        return nullptr;

    auto const numbers = numbers_of(client, id).value_or(SpellNumbers{});
    auto const words = spell_words(client.locale());
    OtherSpell const other = [&](std::uint32_t which) { return numbers_of(client, which); };
    out["text"] = spell_text(text, numbers, other, words);
    out["aura_text"] = spell_text(aura_text, numbers, other, words);
    json::array effects;
    for (std::size_t i = 0; i < 3; ++i)
    {
        auto effect = out["effects"].as_array()[i].as_object();
        if (effect["effect"] == 0)
            continue;
        auto const& of = numbers.effects[i];
        effect["min"] = of.min;
        effect["max"] = of.max;
        effect["period_ms"] = of.period_ms;
        effect["radius"] = of.radius;
        effect["jumps"] = of.targets;
        if (made[i] > 0)
            effect["item"] = item_link(client, made[i]);
        if (auto triggers = spell_named(client, triggered[i]); triggers.is_object())
            effect["spell"] = std::move(triggers);
        effects.push_back(std::move(effect));
    }
    out["effects"] = std::move(effects);
    json::array needed;
    for (auto const& [item, count] : reagents)
    {
        auto one = item_link(client, item);
        one["count"] = count;
        needed.push_back(std::move(one));
    }
    out["reagents"] = std::move(needed);
    json::array held;
    for (auto const item : tools)
        held.push_back(item_link(client, item));
    out["tools"] = std::move(held);

    // Its other ranks: the same name, of the same class, and a rank said.
    json::array ranks;
    if (family != 0)
        client.rows(std::string{spell_link} + "l.Name_lang = ? AND l.NameSubtext_lang <> '' AND s.SpellClassSet = ? "
                                              "AND s.ID IN (SELECT Spell FROM {skill_line_ability}) ORDER BY s.SpellLevel, s.ID LIMIT 30",
            [&](Row row) { ranks.push_back(spell_link_of(row)); }, name, family);
    out["ranks"] = ranks.size() > 1 ? std::move(ranks) : json::array{};
    json::array skills;
    client.rows("SELECT DISTINCT k.ID, l.DisplayName_lang, (SELECT TextureFilename FROM {spell_icon} i WHERE i.ID = k.SpellIconID), a.MinSkillLineRank, k.CategoryID "
                "FROM {skill_line_ability} a JOIN {skill_line} k ON k.ID = a.SkillLine JOIN {skill_line+} l ON l.ID = k.ID WHERE a.Spell = ? LIMIT 8",
        [&](Row row) {
            skills.push_back(json::object{{"id", row.int64(0)}, {"name", row.text_view(1)}, {"icon", icon_of(row.text_view(2))}, {"rank", row.int64(3)},
                {"category", row.int64(4)}});
        },
        id);
    out["skills"] = std::move(skills);
    client.rows("SELECT b.Name_lang, c.Name_lang, c.ID FROM {talent} t JOIN {talent_tab} v ON v.ID = t.TabID JOIN {talent_tab+} b ON b.ID = v.ID "
                "LEFT JOIN {chr_classes+} c ON (v.ClassMask >> (c.ID - 1)) & 1 = 1 "
                "WHERE ?1 IN (t.SpellRank_0, t.SpellRank_1, t.SpellRank_2, t.SpellRank_3, t.SpellRank_4) LIMIT 1",
        [&](Row row) { out["talent"] = json::object{{"tree", row.text_view(0)}, {"class_name", row.text_view(1)}, {"class", row.int64(2)}}; }, id);
    return out;
}

// --- An item -----------------------------------------------------------------------------------------------------------------------

json::value item(Client& client, std::int64_t id)
{
    json::object out;
    auto const* const kind = find_kind("items");
    client.rows(std::format("SELECT {}, x.look FROM {} WHERE x.id = ?", kind->columns, kind->from), [&](Row row) {
        out = kind->row(row);
        out["look"] = row.int64(6);
    }, id);
    if (out.empty())
        return nullptr;
    auto const spells = [&](std::string const& where) {
        json::array found;
        client.rows(std::string{spell_link} + where + " ORDER BY l.Name_lang, s.ID LIMIT 24", [&](Row row) { found.push_back(spell_link_of(row)); }, id);
        return found;
    };
    out["made_by"] = spells(std::format("?1 IN (s.EffectItemType_0, s.EffectItemType_1, s.EffectItemType_2) AND ((s.Effect_0 = {0} AND s.EffectItemType_0 = ?1) "
                                        "OR (s.Effect_1 = {0} AND s.EffectItemType_1 = ?1) OR (s.Effect_2 = {0} AND s.EffectItemType_2 = ?1))",
        effect_makes_item));
    out["used_by"] = spells("?1 IN (s.Reagent_0, s.Reagent_1, s.Reagent_2, s.Reagent_3, s.Reagent_4, s.Reagent_5, s.Reagent_6, s.Reagent_7)");

    json::array sets;
    std::vector<std::pair<json::object, std::array<std::array<std::int64_t, 2>, 8>>> found;
    client.rows("SELECT z.ID, y.Name_lang, z.ItemID_0, z.ItemID_1, z.ItemID_2, z.ItemID_3, z.ItemID_4, z.ItemID_5, z.ItemID_6, z.ItemID_7, z.ItemID_8, z.ItemID_9, "
                "z.SetSpellID_0, z.SetSpellID_1, z.SetSpellID_2, z.SetSpellID_3, z.SetSpellID_4, z.SetSpellID_5, z.SetSpellID_6, z.SetSpellID_7, "
                "z.SetThreshold_0, z.SetThreshold_1, z.SetThreshold_2, z.SetThreshold_3, z.SetThreshold_4, z.SetThreshold_5, z.SetThreshold_6, z.SetThreshold_7 "
                "FROM {item_set} z JOIN {item_set+} y ON y.ID = z.ID WHERE ?1 IN (z.ItemID_0, z.ItemID_1, z.ItemID_2, z.ItemID_3, z.ItemID_4, z.ItemID_5, "
                "z.ItemID_6, z.ItemID_7, z.ItemID_8, z.ItemID_9) LIMIT 4",
        [&](Row row) {
            json::array items;
            for (int i = 0; i < 10; ++i)
                if (row.int64(2 + i) > 0)
                    items.push_back(row.int64(2 + i));
            auto& [set, bonuses] = found.emplace_back();
            set = {{"id", row.int64(0)}, {"name", row.text_view(1)}, {"items", std::move(items)}};
            for (int i = 0; i < 8; ++i)
                bonuses[static_cast<std::size_t>(i)] = {row.int64(12 + i), row.int64(20 + i)};
        },
        id);
    for (auto& [set, bonuses] : found)
    {
        json::array items;
        for (auto const& one : set["items"].as_array())
            items.push_back(item_link(client, one.as_int64()));
        set["items"] = std::move(items);
        std::ranges::sort(bonuses, {}, [](auto const& one) { return one[1]; });
        json::array gives;
        for (auto const& [which, pieces] : bonuses)
            if (auto bonus = spell_named(client, which); bonus.is_object())
            {
                bonus.as_object()["pieces"] = pieces;
                gives.push_back(std::move(bonus));
            }
        set["bonuses"] = std::move(gives);
        sets.push_back(std::move(set));
    }
    out["sets"] = std::move(sets);
    return out;
}

// --- The looks of a creature -------------------------------------------------------------------------------------------------------

json::value creature(Client& client, std::int64_t id)
{
    json::object out;
    std::int64_t model = 0;
    std::array<std::int64_t, 11> worn{};
    client.rows("SELECT d.ID, m.ModelName, d.TextureVariation_0, d.TextureVariation_1, d.TextureVariation_2, d.CreatureModelScale * m.ModelScale, "
                "m.CollisionHeight * d.CreatureModelScale * m.ModelScale, d.ModelID, m.MountHeight, "
                "(SELECT r.Name_lang FROM {chr_races+} r WHERE r.ID = e.DisplayRaceID), e.DisplaySexID, "
                "e.NPCItemDisplay_0, e.NPCItemDisplay_1, e.NPCItemDisplay_2, e.NPCItemDisplay_3, e.NPCItemDisplay_4, e.NPCItemDisplay_5, e.NPCItemDisplay_6, "
                "e.NPCItemDisplay_7, e.NPCItemDisplay_8, e.NPCItemDisplay_9, e.NPCItemDisplay_10 "
                "FROM {creature_display_info} d JOIN {creature_model_data} m ON m.ID = d.ModelID "
                "LEFT JOIN {creature_display_info_extra} e ON e.ID = d.ExtendedDisplayInfoID AND d.ExtendedDisplayInfoID > 0 WHERE d.ID = ?",
        [&](Row row) {
            json::array skins;
            for (int i = 2; i < 5; ++i)
                if (!row.text_view(i).empty())
                    skins.push_back(json::value(row.text_view(i)));
            model = row.int64(7);
            out = {{"id", row.int64(0)}, {"name", model_name(row.text_view(1))}, {"file", row.text_view(1)}, {"skins", std::move(skins)}, {"scale", row.real(5)},
                {"height", row.real(6)}, {"can_be_ridden", row.real(8) > 0}};
            if (!row.is_null(9))
            {
                out["race"] = row.text_view(9);
                out["sex"] = row.int64(10);
                for (int i = 0; i < 11; ++i)
                    worn[static_cast<std::size_t>(i)] = row.int64(11 + i);
            }
        },
        id);
    if (out.empty())
        return nullptr;
    json::array wears;
    for (std::size_t i = 0; i < worn.size(); ++i)
        if (worn[i] > 0)
            client.rows("SELECT InventoryIcon_0 FROM {item_display_info} WHERE ID = ?",
                [&](Row row) { wears.push_back(json::object{{"place", i}, {"look", worn[i]}, {"icon", icon_of(row.text_view(0))}}); }, worn[i]);
    out["wears"] = std::move(wears);
    json::array same;
    client.rows("SELECT ID, TextureVariation_0 FROM {creature_display_info} WHERE ModelID = ? AND ID <> ? ORDER BY ID LIMIT 24",
        [&](Row row) { same.push_back(json::object{{"id", row.int64(0)}, {"skin", row.text_view(1)}}); }, model, id);
    out["same_model"] = std::move(same);
    return out;
}

// --- A zone ------------------------------------------------------------------------------------------------------------------------

std::optional<std::string> read_file(fs::path const& path, std::size_t limit)
{
    std::error_code error;
    auto const size = fs::file_size(path, error);
    std::ifstream in{path, std::ios::binary};
    if (error || size > limit || !in)
        return std::nullopt;
    std::string out(static_cast<std::size_t>(size), '\0');
    if (!in.read(out.data(), static_cast<std::streamsize>(size)))
        return std::nullopt;
    return out;
}

double real_in(json::object const& from, std::string_view name) noexcept
{
    auto const* const value = from.if_contains(name);
    boost::system::error_code error;
    auto const out = value == nullptr ? 0 : value->to_number<double>(error);
    return error ? 0 : out;
}

// Its painted maps, and what is on them, in hundredths of their sides.
json::array maps_of(Client& client, fs::path const& root, std::int64_t area, std::int64_t map, bool whole_map)
{
    json::array out;
    auto const text = read_file(root / link::to_string(client.version()) / "worldmap" / "index.json", max_index);
    boost::system::error_code error;
    auto const index = json::parse(text.value_or(""), error);
    auto const* const all = !error && index.is_object() ? index.get_object().if_contains("maps") : nullptr;
    if (all == nullptr || !all->is_array())
        return out;
    for (auto const& one : all->get_array())
    {
        auto const* const given = one.if_object();
        if (given == nullptr || out.size() >= 16)
            continue;
        auto const* const shown = given->if_contains("shown");
        bool const is_this = number_in(*given, "area") == area || (whole_map && number_in(*given, "map") == map);
        auto image = text_in(*given, "image");
        if (!is_this || shown == nullptr || *shown != true || !image.ends_with(".png"))
            continue;
        image.remove_suffix(4);
        auto const width = real_in(*given, "width");
        auto const height = real_in(*given, "height");
        json::array pins;
        auto const* const to = given->if_contains("to_pixel");
        if (to != nullptr && to->is_object() && width > 0 && height > 0 && number_in(*given, "floor") == 0)
        {
            auto const* const x = to->get_object().if_contains("x");
            auto const* const y = to->get_object().if_contains("y");
            auto const add = [&](std::string_view kind, std::string_view name, double world_x, double world_y) {
                if (x == nullptr || y == nullptr || !x->is_object() || !y->is_object())
                    return;
                auto const across = (world_y * real_in(x->get_object(), "scale") + real_in(x->get_object(), "offset")) / width * 100;
                auto const down = (world_x * real_in(y->get_object(), "scale") + real_in(y->get_object(), "offset")) / height * 100;
                if (across >= 0 && across <= 100 && down >= 0 && down <= 100)
                    pins.push_back(json::object{{"kind", kind}, {"name", name}, {"x", across}, {"y", down}});
            };
            // Without a mount, it is not a place one flies from.
            client.rows("SELECT l.Name_lang, n.Pos_0, n.Pos_1 FROM {taxi_nodes} n JOIN {taxi_nodes+} l ON l.ID = n.ID "
                        "WHERE n.ContinentID = ? AND (n.MountCreatureID_0 <> 0 OR n.MountCreatureID_1 <> 0) ORDER BY n.ID",
                [&](Row row) { add("flight", row.text_view(0), row.real(1), row.real(2)); }, map);
            client.rows("SELECT l.AreaName_lang, n.Loc_0, n.Loc_1 FROM {world_safe_locs} n JOIN {world_safe_locs+} l ON l.ID = n.ID WHERE n.Continent = ? ORDER BY n.ID",
                [&](Row row) { add("graveyard", row.text_view(0), row.real(1), row.real(2)); }, map);
        }
        out.push_back(json::object{{"image", image}, {"floor", number_in(*given, "floor")}, {"width", width}, {"height", height}, {"pins", std::move(pins)}});
    }
    return out;
}

json::value zone(Client& client, fs::path const& root, std::int64_t id)
{
    json::object out;
    std::int64_t map = 0;
    std::int64_t parent = 0;
    std::int64_t type = 0;
    client.rows("SELECT a.ID, l.AreaName_lang, a.ParentAreaID, a.ContinentID, a.ExplorationLevel, m.InstanceType, m.MinLevel, m.MaxLevel, m.MaxPlayers, "
                "(SELECT MapName_lang FROM {map+} w WHERE w.ID = a.ContinentID), (SELECT AreaName_lang FROM {area_table+} p WHERE p.ID = a.ParentAreaID) "
                "FROM {area_table} a JOIN {area_table+} l ON l.ID = a.ID LEFT JOIN {map} m ON m.ID = a.ContinentID WHERE a.ID = ?",
        [&](Row row) {
            parent = row.int64(2);
            map = row.int64(3);
            type = row.int64(5);
            out = {{"id", row.int64(0)}, {"name", row.text_view(1)}, {"map_id", map}, {"map", row.text_view(9)}, {"type", type}, {"level", row.int64(4)},
                {"players", type == 0 ? 0 : row.int64(8)}};
            if (!row.is_null(10))
                out["parent"] = json::object{{"id", parent}, {"name", row.text_view(10)}};
        },
        id);
    if (out.empty())
        return nullptr;
    json::array places;
    client.rows("SELECT a.ID, l.AreaName_lang FROM {area_table} a JOIN {area_table+} l ON l.ID = a.ID WHERE a.ParentAreaID = ? ORDER BY l.AreaName_lang, a.ID LIMIT 200",
        [&](Row row) { places.push_back(json::object{{"id", row.int64(0)}, {"name", row.text_view(1)}}); }, id);
    out["places"] = std::move(places);
    // A place in a zone is shown on the map of the zone.
    auto maps = maps_of(client, root, id, map, type != 0);
    if (maps.empty() && parent != 0)
        maps = maps_of(client, root, parent, map, false);
    out["maps"] = std::move(maps);
    return out;
}

// --- A faction ---------------------------------------------------------------------------------------------------------------------

json::value faction(Client& client, std::int64_t id)
{
    json::object out;
    struct Start
    {
        std::int64_t races = 0;
        std::int64_t classes = 0;
        std::int64_t base = 0;
    };
    std::array<Start, 4> starts;
    client.rows("SELECT f.ID, l.Name_lang, l.Description_lang, f.ReputationIndex, f.ParentFactionID, (SELECT Name_lang FROM {faction+} p WHERE p.ID = f.ParentFactionID), "
                "f.ReputationRaceMask_0, f.ReputationRaceMask_1, f.ReputationRaceMask_2, f.ReputationRaceMask_3, "
                "f.ReputationClassMask_0, f.ReputationClassMask_1, f.ReputationClassMask_2, f.ReputationClassMask_3, "
                "f.ReputationBase_0, f.ReputationBase_1, f.ReputationBase_2, f.ReputationBase_3 FROM {faction} f JOIN {faction+} l ON l.ID = f.ID WHERE f.ID = ?",
        [&](Row row) {
            out = {{"id", row.int64(0)}, {"name", row.text_view(1)}, {"text", row.text_view(2)}, {"reputation", row.int64(3) >= 0}};
            if (!row.is_null(5))
                out["parent"] = json::object{{"id", row.int64(4)}, {"name", row.text_view(5)}};
            for (int i = 0; i < 4; ++i)
                starts[static_cast<std::size_t>(i)] = {row.int64(6 + i), row.int64(10 + i), row.int64(14 + i)};
        },
        id);
    if (out.empty())
        return nullptr;
    auto const names = [&](std::string_view sql, std::int64_t mask) {
        json::array found;
        client.rows(sql, [&](Row row) { found.push_back(json::value(row.text_view(0))); }, mask);
        return found;
    };
    json::array begins;
    if (out["reputation"] == true)
        for (auto const& [races, classes, base] : starts)
            if (races != 0 || classes != 0)
                begins.push_back(json::object{
                    {"races", names("SELECT l.Name_lang FROM {chr_races} r JOIN {chr_races+} l ON l.ID = r.ID WHERE r.Flags & 1 = 0 AND r.ID < 33 AND (?1 >> (r.ID - 1)) & 1 = 1 ORDER BY r.ID", races)},
                    {"classes", names("SELECT Name_lang FROM {chr_classes+} WHERE ID < 33 AND (?1 >> (ID - 1)) & 1 = 1 ORDER BY ID", classes)}, {"base", base}});
    out["starts"] = std::move(begins);
    for (auto const& [key, columns] : {std::pair{"enemies", "t.Enemies_0, t.Enemies_1, t.Enemies_2, t.Enemies_3"}, std::pair{"friends", "t.Friend_0, t.Friend_1, t.Friend_2, t.Friend_3"}})
    {
        json::array found;
        client.rows(std::format("SELECT f.ID, f.Name_lang FROM {{faction+}} f WHERE f.ID <> ?1 AND EXISTS (SELECT 1 FROM {{faction_template}} t WHERE t.Faction = ?1 AND f.ID IN ({})) "
                                "ORDER BY f.Name_lang LIMIT 40", columns),
            [&](Row row) { found.push_back(json::object{{"id", row.int64(0)}, {"name", row.text_view(1)}}); }, id);
        out[key] = std::move(found);
    }
    return out;
}

// --- The talents -------------------------------------------------------------------------------------------------------------------

cm::expected<json::object, Refused> talents(Client& client, std::int64_t wanted)
{
    json::array classes;
    client.rows("SELECT c.ID, l.Name_lang FROM {chr_classes} c JOIN {chr_classes+} l ON l.ID = c.ID WHERE c.ID BETWEEN 1 AND 32 AND EXISTS "
                "(SELECT 1 FROM {talent_tab} t WHERE (t.ClassMask >> (c.ID - 1)) & 1 = 1) ORDER BY c.ID",
        [&](Row row) {
            if (wanted == 0)
                wanted = row.int64(0);
            classes.push_back(json::object{{"id", row.int64(0)}, {"name", row.text_view(1)}});
        });
    if (wanted < 0 || wanted > 32)
        return no("not_found", "no such class");
    // A class of another version: the first one.
    if (!classes.empty() && std::ranges::none_of(classes, [&](json::value const& one) { return one.at("id") == wanted; }))
        wanted = classes.front().at("id").as_int64();
    std::map<std::int64_t, json::array> of_tree;
    client.rows("SELECT t.TabID, t.ID, t.TierID, t.ColumnIndex, t.SpellRank_0, t.SpellRank_1, t.SpellRank_2, t.SpellRank_3, t.SpellRank_4, t.PrereqTalent_0, "
                "t.PrereqRank_0, (SELECT Name_lang FROM {spell+} l WHERE l.ID = t.SpellRank_0), "
                "(SELECT i.TextureFilename FROM {spell} s JOIN {spell_icon} i ON i.ID = s.SpellIconID WHERE s.ID = t.SpellRank_0) "
                "FROM {talent} t JOIN {talent_tab} v ON v.ID = t.TabID WHERE (v.ClassMask >> (?1 - 1)) & 1 = 1 ORDER BY t.TabID, t.TierID, t.ColumnIndex",
        [&](Row row) {
            json::array ranks;
            for (int i = 4; i < 9; ++i)
                if (row.int64(i) > 0)
                    ranks.push_back(row.int64(i));
            json::object one{{"id", row.int64(1)}, {"row", row.int64(2)}, {"column", row.int64(3)}, {"ranks", std::move(ranks)}, {"name", row.text_view(11)},
                {"icon", icon_of(row.text_view(12))}};
            if (row.int64(9) > 0)
                one["needs"] = json::object{{"id", row.int64(9)}, {"rank", row.int64(10) + 1}};
            of_tree[row.int64(0)].push_back(std::move(one));
        },
        wanted);
    json::array trees;
    client.rows("SELECT t.ID, l.Name_lang, (SELECT TextureFilename FROM {spell_icon} i WHERE i.ID = t.SpellIconID) FROM {talent_tab} t JOIN {talent_tab+} l ON l.ID = t.ID "
                "WHERE (t.ClassMask >> (?1 - 1)) & 1 = 1 ORDER BY t.OrderIndex, t.ID",
        [&](Row row) {
            trees.push_back(json::object{{"id", row.int64(0)}, {"name", row.text_view(1)}, {"icon", icon_of(row.text_view(2))}, {"talents", std::move(of_tree[row.int64(0)])}});
        },
        wanted);
    return json::object{{"class", wanted}, {"classes", std::move(classes)}, {"trees", std::move(trees)}};
}

// --- The atlas ---------------------------------------------------------------------------------------------------------------------

// A part of a map that is painted on the continent of another: the client's own table (WorldMapTransforms), the same in 2.4.3 and
// in 3.3.5a, which is not in client.db.
struct Moved
{
    std::int64_t from = 0;
    double min_x = 0;
    double max_x = 0;
    double min_y = 0;
    double max_y = 0;
    std::int64_t to = 0;
    double add_x = 0;
    double add_y = 0;
};
constexpr std::array<Moved, 2> all_moved{{
    {530, 4800, 16000, -10133.333, -2666.667, 0, -2400, 2400},
    {530, -6933.333, 533.333, -16000, -8000, 1, 10133.333, 17600},
}};

std::optional<json::object> image_of(json::object const& painted)
{
    auto image = text_in(painted, "image");
    auto const* const shown = painted.if_contains("shown");
    auto const* const to = painted.if_contains("to_pixel");
    auto const* const x = to != nullptr && to->is_object() ? to->get_object().if_contains("x") : nullptr;
    auto const* const y = to != nullptr && to->is_object() ? to->get_object().if_contains("y") : nullptr;
    if (shown == nullptr || *shown != true || !image.ends_with(".png") || x == nullptr || y == nullptr || !x->is_object() || !y->is_object())
        return std::nullopt;
    image.remove_suffix(4);
    auto const width = real_in(painted, "width");
    auto const height = real_in(painted, "height");
    auto const across = real_in(x->get_object(), "scale");
    auto const down = real_in(y->get_object(), "scale");
    if (width <= 0 || height <= 0 || across == 0 || down == 0)
        return std::nullopt;
    auto const from_x = real_in(x->get_object(), "offset");
    auto const from_y = real_in(y->get_object(), "offset");
    return json::object{{"image", image}, {"floor", number_in(painted, "floor")}, {"width", width}, {"height", height}, {"left", -from_x / across},
        {"right", (width - from_x) / across}, {"top", -from_y / down}, {"bottom", (height - from_y) / down}};
}

// The squares of a continent, each to a zone of `zones` or to none: the client's names smaller places too, and the sea.
json::value grid_of(json::array const& grids, std::int64_t map, std::map<std::int64_t, std::int64_t> const& parents, std::set<std::int64_t> const& zones)
{
    constexpr std::int64_t max_side = 1024;
    for (auto const& one : grids)
    {
        auto const* const given = one.if_object();
        auto const* const runs = given != nullptr ? given->if_contains("runs") : nullptr;
        if (runs == nullptr || !runs->is_array() || number_in(*given, "map") != map)
            continue;
        auto const side = number_in(*given, "side");
        auto const size = real_in(*given, "size");
        auto const& all = runs->get_array();
        if (side <= 0 || side > max_side || size <= 0 || all.size() % 2 != 0)
            return nullptr;
        json::array out;
        std::int64_t last = -1;
        std::int64_t count = 0;
        std::int64_t squares = 0;
        for (std::size_t i = 0; i < all.size(); i += 2)
        {
            if (!all[i].is_int64() || !all[i + 1].is_int64() || all[i + 1].get_int64() <= 0 || all[i + 1].get_int64() > side * side)
                return nullptr;
            auto area = all[i].get_int64();
            for (int up = 0; up < 8 && !zones.contains(area); ++up) // a place, its zone
            {
                auto const parent = parents.find(area);
                area = parent == parents.end() ? 0 : parent->second;
            }
            area = zones.contains(area) ? area : 0;
            squares += all[i + 1].get_int64();
            if (area != last && count != 0)
            {
                out.emplace_back(last);
                out.emplace_back(count);
                count = 0;
            }
            last = area;
            count += all[i + 1].get_int64();
        }
        if (squares != side * side)
            return nullptr;
        out.emplace_back(last);
        out.emplace_back(count);
        return json::object{{"side", side}, {"size", size}, {"runs", std::move(out)}};
    }
    return nullptr;
}

json::object atlas(Client& client, fs::path const& root)
{
    auto const names = [&](std::string_view sql) {
        json::object out;
        client.rows(sql, [&](Row row) { out[std::to_string(row.int64(0))] = row.text_view(1); });
        return out;
    };
    auto areas = names("SELECT l.ID, l.AreaName_lang FROM {area_table} a JOIN {area_table+} l ON l.ID = a.ID WHERE a.ParentAreaID = 0");
    auto maps = names("SELECT ID, MapName_lang FROM {map+}");
    std::map<std::int64_t, std::int64_t> parents;
    client.rows("SELECT ID, ParentAreaID FROM {area_table} WHERE ParentAreaID <> 0", [&](Row row) { parents[row.int64(0)] = row.int64(1); });

    auto const text = read_file(root / link::to_string(client.version()) / "worldmap" / "index.json", max_index);
    boost::system::error_code error;
    auto const index = json::parse(text.value_or(""), error);
    auto const list = [&](std::string_view name) {
        auto const* const found = !error && index.is_object() ? index.get_object().if_contains(name) : nullptr;
        return found != nullptr && found->is_array() ? found->get_array() : json::array{};
    };

    struct Zone
    {
        std::int64_t map = 0;
        std::string name;
        json::array images;
        std::int64_t continent = -1;
    };
    std::map<std::int64_t, json::array> continents; // their images, by map
    std::map<std::int64_t, Zone> zones;             // by area
    auto const painted = list("maps");
    for (auto const& one : painted)
        if (auto const* const given = one.if_object(); given != nullptr && number_in(*given, "area") == 0)
            if (auto image = image_of(*given))
                continents[number_in(*given, "map")].push_back(std::move(*image));
    for (auto const& one : painted)
    {
        auto const* const given = one.if_object();
        auto const area = given != nullptr ? number_in(*given, "area") : 0;
        auto const map = given != nullptr ? number_in(*given, "map") : 0;
        auto const image = area != 0 ? image_of(*given) : std::nullopt;
        if (!image)
            continue;
        // On another continent than its own, when its middle is in a part that is painted there.
        auto on = map;
        auto const x = (real_in(*image, "top") + real_in(*image, "bottom")) / 2;
        auto const y = (real_in(*image, "left") + real_in(*image, "right")) / 2;
        for (auto const& moved : all_moved)
            if (moved.from == map && x >= moved.min_x && x <= moved.max_x && y >= moved.min_y && y <= moved.max_y)
                on = moved.to;
        if (!continents.contains(on))
            continue; // a battleground, a dungeon
        auto& zone = zones[area];
        if (zone.continent < 0)
        {
            auto const name = areas.find(std::to_string(area));
            zone = {.map = map, .name = name != areas.end() ? std::string{std::string_view{name->value().get_string()}} : std::string{text_in(*given, "name")}, .images = {}, .continent = on};
        }
        zone.images.push_back(*image);
    }

    auto const grids = list("grids");
    json::array out;
    for (auto& [map, images] : continents)
    {
        std::vector<std::pair<std::int64_t, Zone const*>> its;
        std::set<std::int64_t> its_areas;
        for (auto const& [area, zone] : zones)
            if (zone.continent == map)
            {
                its.emplace_back(area, &zone);
                its_areas.insert(area);
            }
        std::ranges::sort(its, {}, [](auto const& one) { return std::pair{std::string_view{one.second->name}, one.first}; });
        json::array its_zones;
        for (auto const& [area, zone] : its)
            its_zones.push_back(json::object{{"area", area}, {"map", zone->map}, {"name", zone->name}, {"images", zone->images}});
        json::array its_moved;
        for (auto const& moved : all_moved)
            if (moved.to == map && client.version() != Expansion::classic)
                its_moved.push_back(json::object{{"map", moved.from}, {"min_x", moved.min_x}, {"max_x", moved.max_x}, {"min_y", moved.min_y},
                    {"max_y", moved.max_y}, {"add_x", moved.add_x}, {"add_y", moved.add_y}});
        auto const name = maps.find(std::to_string(map));
        out.push_back(json::object{{"map", map}, {"name", name != maps.end() ? name->value() : json::value(std::to_string(map))}, {"images", std::move(images)},
            {"zones", std::move(its_zones)}, {"moved", std::move(its_moved)}, {"grid", grid_of(grids, map, parents, its_areas)}});
    }
    json::object found{{"continents", std::move(out)}, {"areas", std::move(areas)}, {"maps", std::move(maps)},
        {"races", names("SELECT ID, Name_lang FROM {chr_races+}")}, {"classes", names("SELECT ID, Name_lang FROM {chr_classes+}")}};
    if (continents.empty() || grids.empty())
        found["redo"] = extract::command_for(root, client.version(), parts::maps);
    return found;
}

} // namespace

// ----------------------------------------------------------------------------------------------------------------------------------

json::object GameData::state() const
{
    json::array out;
    for (auto const version : versions)
    {
        json::object one{{"version", link::to_string(version)}};
        auto client = Client::open(m_root, version, {});
        if (client)
        {
            json::object counts;
            for (auto const& kind : kinds)
                counts[kind.name] = client->number(std::format("SELECT count(*) FROM {{{}}}", kind.table));
            counts["talents"] = client->number("SELECT count(*) FROM {talent}");
            if (auto why = client->why(); !why.empty())
                client = cm::unexpected(std::move(why));
            else
                one["counts"] = std::move(counts);
        }
        if (!client)
        {
            // The three parts at once: the page wants them all.
            auto command = extract::command_for(m_root, version, parts::database);
            command.resize(command.rfind(" --only "));
            one["why"] = client.error();
            one["command"] = command;
        }
        else
            for (auto const& part : {parts::icons, parts::maps})
                // Those of an older cm_extract are shown all the same: what the maps lack is said where it matters (the atlas), and a
                // player without a face shows its level.
                if (std::error_code error; !extract::find_part(m_root, version, part) &&
                    !fs::exists(m_root / link::to_string(version) / part.place / "index.json", error))
                    one[part.name == parts::icons.name ? "no_icons" : "no_maps"] = extract::command_for(m_root, version, part);
        out.push_back(std::move(one));
    }
    return {{"versions", std::move(out)}};
}

cm::expected<json::object, Refused> GameData::ask(json::object const& question) const
{
    auto const what = text_in(question, "what");
    if (what == "state")
        return state();
    auto const version = link::parse_expansion(text_in(question, "version"));
    if (!version)
        return no("bad_request", "which version of the game?");
    auto client = Client::open(m_root, *version, text_in(question, "language"));
    if (!client)
        return no("no_data", client.error());
    cm::expected<json::object, Refused> out = no("bad_request", "not a question");
    if (what == "talents")
        out = talents(*client, number_in(question, "class"));
    else if (what == "atlas")
        out = atlas(*client, m_root);
    else if (auto const* const kind = find_kind(text_in(question, "kind")); kind != nullptr && what == "list")
        out = list(*client, *kind, question);
    else if (kind != nullptr && what == "one")
    {
        auto const id = number_in(question, "id");
        auto found = kind->name == "spells"      ? spell(*client, id)
                     : kind->name == "items"     ? item(*client, id)
                     : kind->name == "creatures" ? creature(*client, id)
                     : kind->name == "zones"     ? zone(*client, m_root, id)
                                                 : faction(*client, id);
        if (found.is_object())
            out = std::move(found.get_object());
        else
            out = no("not_found", "no such number in this version of the game");
    }
    if (auto why = client->why(); !why.empty())
        return no("no_data", std::move(why));
    return out;
}

cm::expected<std::string, Refused> GameData::picture(std::string_view name) const
{
    auto const first = name.find('/');
    auto const second = first == std::string_view::npos ? first : name.find('/', first + 1);
    if (second == std::string_view::npos || !name.ends_with(".png"))
        return no("not_found", {});
    auto const version = name.substr(0, first);
    auto const part = name.substr(first + 1, second - first - 1);
    auto const file = name.substr(second + 1);
    // Nothing of what is asked for can leave the folder, nor be anything else than a picture of cm_extract.
    bool const plain = std::ranges::all_of(file.substr(0, file.size() - 4), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_'; });
    if (std::ranges::none_of(versions, [&](Expansion one) { return link::to_string(one) == version; }) || (part != parts::icons.place && part != parts::maps.place) ||
        file.size() <= 4 || file.size() > 128 || !plain)
        return no("not_found", {});
    auto out = read_file(m_root / version / part / file, max_picture);
    if (!out || !out->starts_with("\x89PNG\r\n\x1a\n"))
        return no("not_found", {});
    return std::move(*out);
}

} // namespace cm::web
