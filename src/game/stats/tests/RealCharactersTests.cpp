// SPDX-License-Identifier: MIT
// Hundreds of characters of the official servers, computed again from what they wore, knew and had on them, against what
// their clients were sent. CM_REAL_CHARACTERS names the file they are in, CM_REAL_CLIENT_DATA the folder of cm_extract; they
// are no one's but their owner's: without them, passed over. Every field is counted, and how many are found is said: the
// spells are those of one version of the client, the characters of many.
#include "extract/manifest/Manifest.h"
#include "game/stats/Sources.h"
#include "game/stats/Stats.h"
#include "gamedata/BaseStats.h"
#include "gamedata/Spells.h"

#include <cm/paths/Paths.h>

#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace cm::stats;
using cm::link::Expansion;
namespace gamedata = cm::gamedata;

namespace
{

struct Real
{
    Expansion version = Expansion::tbc;
    int build = 0;
    std::uint64_t packet = 0;
    int race = 0;
    Character character;
    std::uint32_t form = 0;
    bool whole = true; // every item is known
    std::deque<Item> items;
    std::vector<WornItem> worn;
    Item const* ammunition = nullptr;
    std::vector<SkillRank> skills;
    std::vector<std::uint32_t> known;
    std::vector<std::pair<std::uint32_t, std::int32_t>> auras; // the spell, how many times
    std::map<std::string, double> sent;
};

Item item_of(std::istringstream& in)
{
    Item item;
    int number = 0;
    in >> number;
    item.item_class = static_cast<std::uint8_t>(number);
    in >> number;
    item.item_subclass = static_cast<std::uint8_t>(number);
    in >> item.armor;
    for (auto& resistance : item.resistances)
        in >> resistance;
    in >> item.block >> item.delay_ms >> item.item_set;
    for (auto& bonus : item.bonuses)
    {
        in >> number >> bonus.amount;
        bonus.type = static_cast<std::uint8_t>(number);
    }
    for (auto& damage : item.damages)
        in >> damage.min >> damage.max;
    for (auto& spell : item.spells)
        in >> spell;
    in >> item.scaling >> item.scaling_mask >> number;
    item.damages[0].school = static_cast<std::uint8_t>(number);
    return item;
}

std::vector<std::unique_ptr<Real>> read_characters(std::filesystem::path const& file)
{
    std::vector<std::unique_ptr<Real>> all;
    std::ifstream in{file};
    BOOST_TEST_REQUIRE(in.good());
    for (std::string line; std::getline(in, line);)
    {
        std::istringstream words{line};
        std::string kind;
        words >> kind;
        if (kind == "character")
        {
            all.push_back(std::make_unique<Real>());
            auto& c = *all.back();
            std::string version;
            int class_id = 0;
            int level = 0;
            words >> version >> c.build >> c.packet >> c.race >> class_id >> level >> c.character.defense_skill;
            for (auto& skill : c.character.weapon_skills)
                words >> skill;
            words >> c.character.can_dual_wield >> c.character.can_parry >> c.character.can_block >> c.form >> c.whole;
            c.version = version == "tbc" ? Expansion::tbc : Expansion::wotlk;
            c.character.class_id = static_cast<std::uint8_t>(class_id);
            c.character.level = static_cast<std::uint8_t>(level);
            continue;
        }
        auto& c = *all.back();
        if (kind == "item")
        {
            WornItem worn;
            int slot = 0;
            std::uint32_t entry = 0;
            words >> slot >> entry;
            c.items.push_back(item_of(words));
            worn.slot = static_cast<std::uint8_t>(slot);
            worn.item = &c.items.back();
            for (auto& enchantment : worn.enchantments)
                words >> enchantment;
            words >> worn.random >> worn.suffix_points;
            c.worn.push_back(worn);
        }
        else if (kind == "ammunition")
        {
            c.items.push_back(item_of(words));
            c.ammunition = &c.items.back();
        }
        else if (kind == "known")
            for (std::uint32_t spell = 0; words >> spell;)
                c.known.push_back(spell);
        else
            for (std::string word; words >> word;)
            {
                auto const cut = word.find_first_of(":=");
                if (kind == "sent")
                    c.sent.emplace(word.substr(0, cut), std::stod(word.substr(cut + 1)));
                else if (kind == "auras")
                    c.auras.emplace_back(std::stoul(word), std::stoi(word.substr(cut + 1)));
                else
                    c.skills.push_back({static_cast<std::uint16_t>(std::stoul(word)), static_cast<std::uint16_t>(std::stoul(word.substr(cut + 1)))});
            }
    }
    return all;
}

struct Client
{
    std::optional<StatTables> rates;
    std::optional<gamedata::ItemBonuses> bonuses;
    std::optional<gamedata::BaseStats> bases;
    gamedata::Table<gamedata::Spell> spells;
};

// The attacks whose weapon is one the spell asks, or nothing when what it asks is not worn.
std::optional<std::uint8_t> attacks_of(gamedata::Spell const& spell, Real const& c)
{
    auto const fits = [&](Item const& item) {
        return item.item_class == spell.equipped_item_class && ((static_cast<std::uint32_t>(spell.equipped_item_subclass) >> item.item_subclass) & 1U) != 0;
    };
    std::uint8_t attacks = 0;
    bool any = false;
    for (auto const& worn : c.worn)
        if (worn.slot < slot::equipment_end && fits(*worn.item))
        {
            any = true;
            if (worn.slot >= slot::main_hand && worn.slot <= slot::ranged)
                attacks = static_cast<std::uint8_t>(attacks | (1U << (worn.slot - slot::main_hand)));
        }
    if (spell.equipped_item_class == item_class::weapon)
    {
        // Bare hands are of a kind too.
        for (std::size_t i = 0; i < 2; ++i)
            if (std::ranges::none_of(c.worn, [&](WornItem const& worn) { return worn.slot == slot::main_hand + i; }) &&
                ((static_cast<std::uint32_t>(spell.equipped_item_subclass) >> 13U) & 1U) != 0)
                attacks = static_cast<std::uint8_t>(attacks | (1U << i));
        return attacks;
    }
    return any ? std::optional<std::uint8_t>{7} : std::nullopt;
}

void add_spell(Client const& client, Real const& c, std::uint32_t id, Source source, std::int32_t amount, std::int32_t times,
               std::vector<Contribution>& lines)
{
    auto const* const spell = client.spells.find(id);
    if (spell == nullptr)
        return;
    std::uint8_t attacks = 7;
    if (source.kind != Source::Kind::aura)
    {
        if (spell->shapeshift_mask[0] != 0 && (c.form == 0 || ((spell->shapeshift_mask[0] >> (c.form - 1)) & 1U) == 0))
            return;
        if (spell->equipped_item_class >= 0)
        {
            auto const which = attacks_of(*spell, c);
            if (!which)
                return;
            attacks = *which;
        }
    }
    static std::set<int> const puts_an_aura{6, 27, 35, 65, 119, 128, 129, 143};
    for (std::size_t i = 0; i < 3; ++i)
    {
        if (!puts_an_aura.contains(spell->effect[i]))
            continue;
        auto points = static_cast<double>(spell->effect_base_points[i] + (spell->effect_die_sides[i] != 0 ? 1 : 0));
        auto const level = spell->max_level != 0 ? std::min<std::uint32_t>(c.character.level, spell->max_level) : c.character.level;
        if (level > spell->spell_level)
            points += static_cast<double>(spell->effect_real_points_per_level[i]) * (level - spell->spell_level);
        AuraEffect const effect{.spell = id,
                                .effect = static_cast<std::uint8_t>(i),
                                .type = spell->effect_aura[i],
                                .misc = spell->effect_misc_value[i],
                                .misc_b = spell->effect_misc_value_b[i],
                                .amount = (amount != 0 ? amount : static_cast<std::int32_t>(points)) * times,
                                .asks_weapon = source.kind != Source::Kind::aura && spell->equipped_item_class == item_class::weapon,
                                .attacks = attacks};
        aura_lines(c.version, effect, source, lines);
    }
}

Modifiers modifiers_of(Client const& client, Real const& c)
{
    std::vector<Contribution> lines;
    std::vector<GivenSpell> given;
    auto const gems = gem_counts(*client.bonuses, c.worn);
    for (auto const& item : c.worn)
        item_lines(*client.bonuses, item, gems, lines, given);
    for (auto const& spell : given)
        add_spell(client, c, spell.spell, {Source::Kind::item, spell.slot}, spell.amount, 1, lines);
    for (auto const& [set, spell] : set_spells(*client.bonuses, c.worn, c.skills))
        add_spell(client, c, spell, {Source::Kind::set, set}, 0, 1, lines);
    std::set<std::uint32_t> passives;
    for (auto const id : c.known)
        if (auto const* const spell = client.spells.find(id); spell != nullptr && (spell->attributes & 0x40U) != 0)
            passives.insert(id);
    static std::map<std::uint32_t, std::vector<std::uint32_t>> const of_forms{{17, {21156}}, {18, {7376}}, {19, {7381}},  {1, {3025}},
                                                                             {5, {1178}},   {8, {9635}},  {31, {24905}}, {2, {5420, 34123}}};
    if (auto const found = of_forms.find(c.form); found != of_forms.end())
        passives.insert(found->second.begin(), found->second.end());
    for (auto const id : passives)
        add_spell(client, c, id, {Source::Kind::passive, id}, 0, 1, lines);
    std::uint32_t number = 0;
    for (auto const& [id, times] : c.auras)
        if (!passives.contains(id))
        {
            auto const* const spell = client.spells.find(id);
            bool const passive = spell != nullptr && (spell->attributes & 0x40U) != 0;
            add_spell(client, c, id, {passive ? Source::Kind::passive : Source::Kind::aura, ++number}, 0, times, lines);
        }
    Modifiers out;
    out.add(lines);
    return out;
}

std::map<std::string, double> shown(Stats const& s, Real const& c)
{
    std::map<std::string, double> out;
    auto const real = [](float value) { return static_cast<double>(value); };
    for (std::size_t i = 0; i < 5; ++i)
    {
        out[std::format("attribute{}", i)] = s.attributes[i];
        out[std::format("attribute_up{}", i)] = s.attributes_up[i];
    }
    out["base_health"] = s.base_health;
    out["base_mana"] = s.base_mana;
    out["health"] = s.max_health;
    out["mana"] = s.max_mana;
    for (std::size_t i = 0; i < 7; ++i)
    {
        out[std::format("resistance{}", i)] = s.resistances[i];
        out[std::format("resistance_up{}", i)] = s.resistances_up[i];
        out[std::format("spell_crit{}", i)] = real(s.spell_crit[i].shown);
        out[std::format("spell_damage{}", i)] = s.spell_damage_up[i];
        out[std::format("spell_factor{}", i)] = real(s.spell_damage_factor[i]);
    }
    out["power"] = s.attack_power.base;
    out["power_up"] = s.attack_power.up;
    out["ranged"] = s.ranged_attack_power.base;
    out["ranged_up"] = s.ranged_attack_power.up;
    for (std::size_t i = 0; i < attack::count; ++i)
    {
        out[std::format("min{}", i)] = real(s.attacks[i].min);
        out[std::format("max{}", i)] = real(s.attacks[i].max);
        out[std::format("time{}", i)] = s.attacks[i].time_ms;
        out[std::format("crit{}", i)] = real(s.attacks[i].crit.shown);
    }
    out["block_value"] = s.block_value;
    out["block"] = real(s.block.shown);
    out["dodge"] = real(s.dodge.shown);
    out["parry"] = real(s.parry.shown);
    out["expertise"] = s.attacks[0].expertise;
    out["healing"] = s.healing;
    out["mana_regen"] = real(s.mana_regen);
    out["mana_regen_casting"] = real(s.mana_regen_casting);
    for (std::size_t i = 0; i < (c.version == Expansion::tbc ? 24U : 25U); ++i)
        out[std::format("rating{}", i)] = s.ratings[i];
    return out;
}

} // namespace

BOOST_AUTO_TEST_CASE(real_characters)
{
    auto const* const file = std::getenv("CM_REAL_CHARACTERS");
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    if (file == nullptr || where == nullptr)
    {
        BOOST_TEST_MESSAGE("CM_REAL_CHARACTERS or CM_REAL_CLIENT_DATA is not set: passed over");
        return;
    }
    auto const all = read_characters(cm::paths::from_utf8(file));
    auto const root = cm::paths::from_utf8(where);
    std::map<Expansion, Client> clients;
    for (auto const version : {Expansion::tbc, Expansion::wotlk})
    {
        auto data = gamedata::ClientData::open(root, version);
        BOOST_TEST_REQUIRE(data.has_value(), (data ? "" : data.error()));
        auto& client = clients[version];
        auto rates = StatTables::read(*data);
        auto bonuses = gamedata::ItemBonuses::read(*data);
        auto spells = data->read<gamedata::Spell>();
        auto bases = gamedata::BaseStats::read(std::filesystem::path{CM_TABLES}, version);
        BOOST_TEST_REQUIRE((rates && bonuses && spells && bases));
        client.rates = std::move(*rates);
        client.bonuses = std::move(*bonuses);
        client.spells = std::move(*spells);
        client.bases = std::move(*bases);
    }
    struct Count
    {
        std::size_t good = 0;
        std::size_t all = 0;
    };
    std::map<int, Count> builds;
    std::map<std::string, std::map<Expansion, Count>> fields;
    bool const detailed = std::getenv("CM_REAL_DETAILS") != nullptr;
    for (auto const& c : all)
    {
        if (!c->whole)
            continue;
        auto const& client = clients.at(c->version);
        auto const base = client.bases->of(static_cast<std::uint8_t>(c->race), c->character.class_id, c->character.level);
        BOOST_TEST_REQUIRE(base.has_value());
        c->character.base = *base;
        if (c->version == Expansion::wotlk && c->build < 10958) // before 3.3 the races were those of 2.4.3
            for (std::size_t i = 0; i < 5; ++i)
            {
                auto const race = static_cast<std::uint8_t>(c->race);
                auto const of = [&](Expansion version) {
                    return clients.at(version).bases->of(race, 1, 1)->attributes[i]; // any class says what a race adds
                };
                c->character.base.attributes[i] = static_cast<std::uint16_t>(base->attributes[i] + of(Expansion::tbc) - of(Expansion::wotlk));
            }
        static std::map<std::uint32_t, FightingForm> const forms{{1, {1000, true, true}}, {5, {2500, false, true}}, {8, {2500, false, true}}};
        if (auto const form = forms.find(c->form); form != forms.end())
            c->character.form = form->second;
        for (auto& item : c->items)
            item = at_level(*client.bonuses, item, c->character.level);
        for (auto const id : c->known)
            if (auto const* const spell = client.spells.find(id); spell != nullptr)
                c->character.can_parry = c->character.can_parry || std::ranges::contains(spell->effect, std::uint8_t{22});
        auto const modifiers = modifiers_of(client, *c);
        auto const got = shown(compute(*client.rates, c->character, modifiers, worn_weapons(c->worn, c->ammunition)), *c);
        std::string wrong;
        for (auto const& [name, value] : got)
        {
            auto const sent = c->sent.find(name);
            if (sent == c->sent.end())
                continue;
            bool const good = std::abs(value - sent->second) <= (name == "dodge" ? 0.03 : 0.0011) + std::abs(sent->second) * 2.0e-6;
            auto& field = fields[name][c->version];
            ++field.all;
            ++builds[c->build].all;
            field.good += good ? 1 : 0;
            builds[c->build].good += good ? 1 : 0;
            if (!good)
                wrong += std::format(" {}={:.6g}/{:.6g}", name, value, sent->second);
        }
        if (detailed)
            BOOST_TEST_MESSAGE(std::format("{} #{} race {} class {} level {} form {}:{}", c->build, c->packet, c->race, c->character.class_id,
                                           c->character.level, c->form, wrong));
    }
    for (auto const& [name, versions] : fields)
    {
        std::string line = std::format("{:20}", name);
        for (auto const& [version, count] : versions)
            line += std::format(" {} {:5}/{:5} {:5.1f} %", cm::link::to_string(version), count.good, count.all, 100.0 * static_cast<double>(count.good) / static_cast<double>(count.all));
        BOOST_TEST_MESSAGE(line);
    }
    for (auto const& [build, count] : builds)
        BOOST_TEST_MESSAGE(std::format("{}: {} fields of {} found, {:.1f} %", build, count.good, count.all, 100.0 * static_cast<double>(count.good) / static_cast<double>(count.all)));
    BOOST_TEST(all.size() > 0U);
}
