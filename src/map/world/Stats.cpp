// SPDX-License-Identifier: MIT
#include "map/world/Stats.h"

#include "map/world/Items.h"

#include "game/client/packets/Vitals.h"
#include "map/world/Afar.h"
#include "map/world/AuraRules.h"
#include "map/world/Auras.h"
#include "map/world/Book.h"
#include "map/world/Controls.h"
#include "map/world/Chat.h"
#include "map/world/Death.h"
#include "map/world/Fighting.h"
#include "map/world/Runes.h"
#include "map/world/Shared.h"
#include "map/world/Shots.h"
#include "map/world/Sight.h"
#include "map/world/StatFields.h"
#include "map/world/Swings.h"
#include "map/world/Talents.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace cm::map::world
{

using client::Field;
using client::Opcode;
using rules::Rule;
using namespace std::chrono_literals;

namespace
{

constexpr auto comes_back_every = 2s; // what comes in between is counted: the pace alone, not how much
constexpr std::uint32_t defense = 95;
constexpr std::uint32_t unarmed = 162;
constexpr std::uint8_t every_attack = 7;
constexpr std::uint8_t dual_wield = 40; // effects of what it knows
constexpr std::uint8_t parry = 22;
constexpr std::uint8_t block = 23;
constexpr std::uint8_t druid = 11;

// What its outfit comes to.
struct Gear
{
    std::vector<cm::stats::Contribution> lines;
    cm::stats::Worn weapons;
    std::array<std::uint16_t, 3> weapon_skills{162, 162, 162}; // of what is in each hand, and shoots; 162: unarmed
    std::array<std::uint32_t, 3> weapon_kinds{};               // its subclass, a bit; 0: nothing there
    std::uint32_t armour_kinds = 0;                            // likewise, all that is worn
    std::array<cm::stats::Item::Damage, 3> more{};             // the second damage of each weapon
};

struct Computed
{
    cm::stats::Stats stats;
};

struct Regen
{
    Clock::time_point last;
    std::optional<Clock::time_point> spell; // that cost mana
    double health = 0;                      // of a point, not given yet
    std::array<double, 7> powers{};         // likewise; in 3.3.5a, all that came and is not in the field yet, below 0 for what went
    Clock::time_point counted{};            // 3.3.5a: these, until then
};
constexpr std::array<std::uint8_t, 4> flowing{0, 1, 3, 6};

struct Pool
{
    Field now{};
    Field most{};
};
std::optional<Pool> pool(std::uint8_t power)
{
    switch (power)
    {
    case 0: return Pool{Field::UNIT_FIELD_POWER1, Field::UNIT_FIELD_MAXPOWER1};
    case 1: return Pool{Field::UNIT_FIELD_POWER2, Field::UNIT_FIELD_MAXPOWER2};
    case 2: return Pool{Field::UNIT_FIELD_POWER3, Field::UNIT_FIELD_MAXPOWER3};
    case 3: return Pool{Field::UNIT_FIELD_POWER4, Field::UNIT_FIELD_MAXPOWER4};
    case 6: return Pool{Field::UNIT_FIELD_POWER7, Field::UNIT_FIELD_MAXPOWER7};
    default: return std::nullopt;
    }
}

// `now` moved by `amount`, within 0 and `most`; a part of a point is kept for the next time.
std::uint32_t moved(std::uint32_t now, std::uint32_t most, double amount, double& kept)
{
    auto const sum = kept + amount;
    auto const whole = std::trunc(sum);
    auto const to = static_cast<double>(now) + whole;
    if (!std::isfinite(sum) || to >= static_cast<double>(most) || to <= 0)
    {
        kept = 0;
        return to <= 0 ? 0 : most;
    }
    kept = sum - whole;
    return static_cast<std::uint32_t>(to);
}

// The mana comes back more slowly so long after a spell. The client of 3.3.5a counts it by itself.
std::chrono::milliseconds slowed_by_a_spell(MapCopy const& m)
{
    return client::since(link::Expansion::wotlk) ? 5s : time_of(m, Rule::regen_mana_delay);
}

// Of a power, in a second; below 0: it goes away.
double pace_of(MapCopy const& m, entt::entity who, std::uint8_t power, bool after_a_spell)
{
    auto const* const stats = stats_of(m, who);
    if (stats == nullptr || m.get(who, Field::UNIT_FIELD_HEALTH) == 0 || (m.get(who, Field::PLAYER_FLAGS) & player_flag::ghost) != 0)
        return 0;
    auto const times = [&](Rule rule) { return m.shared().game.of(rule); };
    auto const shown = power_kind(m, who);
    // Its mana comes back to a druid whatever its form is; since 3.x its energy too. Its rage stays as it was when it is no bear.
    switch (power)
    {
    case 0: return times(Rule::regen_mana) * (after_a_spell ? stats->mana_regen_casting : stats->mana_regen);
    case 1: return shown != 1 ? 0 : stats->rage_regen - (in_combat(m, who) ? 0 : times(Rule::power_rage_loss) * stats->rage_decay);
    case 3:
        if (shown != 3 && !(client::since(link::Expansion::wotlk) && m.registry().get<Character>(who).identity.class_id == druid))
            return 0;
        return times(Rule::regen_energy) * stats->energy_regen;
    case 6: return shown != 6 ? 0 : stats->runic_regen - (in_combat(m, who) ? 0 : times(Rule::power_runic_loss) * stats->rage_decay);
    default: return 0;
    }
}

// 3.3.5a: what came of a power since it was counted.
double came(MapCopy const& m, entt::entity who, Regen const& regen, std::uint8_t power)
{
    auto const over = [](Clock::duration time) { return std::chrono::duration<double>(std::max(time, Clock::duration{0})).count(); };
    // The five seconds after a spell may end in the middle of it.
    auto const slow_until = power == 0 && regen.spell ? std::clamp(*regen.spell + slowed_by_a_spell(m), regen.counted, std::max(m.now(), regen.counted)) : regen.counted;
    return pace_of(m, who, power, true) * over(slow_until - regen.counted) + pace_of(m, who, power, false) * over(m.now() - slow_until);
}

struct Counted
{
    std::uint32_t now = 0;
    double kept = 0;
};
Counted counted(MapCopy const& m, entt::entity who, std::uint8_t power, Pool const& its)
{
    Counted out{.now = m.get(who, its.now), .kept = 0};
    auto const* const regen = client::since(link::Expansion::wotlk) ? m.registry().try_get<Regen>(who) : nullptr;
    if (regen == nullptr)
        return out;
    out.kept = regen->powers.at(power);
    if (auto const amount = came(m, who, *regen, power); amount != 0 || out.kept != 0)
        out.now = moved(out.now, m.get(who, its.most), amount, out.kept);
    return out;
}

// What is not in the fields yet goes into this one.
void is_now(MapCopy& m, entt::entity who, std::uint8_t power, Pool const& its, std::uint32_t value)
{
    count_powers(m, who);
    if (auto* const regen = client::since(link::Expansion::wotlk) ? m.registry().try_get<Regen>(who) : nullptr)
        regen->powers.at(power) -= std::trunc(regen->powers.at(power));
    m.set(who, its.now, value, m.by(who));
}

// `by_itself`: it came back, or went away. Its client is not told of that apart.
void set_power(MapCopy& m, entt::entity who, std::uint8_t power, std::uint32_t value, bool by_itself = false)
{
    auto const its = pool(power);
    if (!its)
        return;
    bool const other = m.get(who, its->now) != value;
    is_now(m, who, power, *its, value);
    if (other && !by_itself && client::present(Opcode::SMSG_POWER_UPDATE))
        m.send(watchers(m, who, true), Opcode::SMSG_POWER_UPDATE, client::write_power_update(m.ref(who).guid, power, value));
}

cm::stats::FightingForm fighting_form(std::uint8_t form)
{
    switch (form)
    {
    case 1: return {.attack_time_ms = 1000, .agility_attack_power = true, .feral = true};
    case 5:
    case 8: return {.attack_time_ms = 2500, .agility_attack_power = false, .feral = true};
    default: return {};
    }
}

cm::stats::Source source_of(Aura const& aura, std::uint8_t form)
{
    using Kind = cm::stats::Source::Kind;
    switch (aura.origin)
    {
    case Aura::Origin::passive: return {Kind::passive, aura.spell};
    case Aura::Origin::form: return {Kind::form, form};
    case Aura::Origin::worn:
        return aura.source >= set_source ? cm::stats::Source{Kind::set, aura.source - set_source} : cm::stats::Source{Kind::item, aura.source};
    case Aura::Origin::cast: break;
    }
    return {Kind::aura, aura.id};
}

std::uint16_t with_bonus(MapCopy const& m, entt::entity who, std::uint32_t skill, std::vector<cm::stats::SkillBonus> const& bonuses)
{
    auto const value = skill_value(m, who, skill);
    if (!value)
        return 0;
    std::int64_t out = *value;
    if (auto const at = std::ranges::find(bonuses, skill, &cm::stats::SkillBonus::skill); at != bonuses.end())
        out += std::int64_t{at->temporary} + at->lasting;
    return static_cast<std::uint16_t>(std::clamp<std::int64_t>(out, 0, 0xFFFF));
}

void show_skill_bonuses(MapCopy& m, entt::entity who, std::vector<cm::stats::SkillBonus> const& bonuses)
{
    each_shown_skill(m.registry().get<Character>(who).rows, [&](std::uint16_t place, link::msg::gen::CharacterSkillRow const& row) {
        auto const at = std::ranges::find(bonuses, static_cast<std::uint32_t>(row.skill_id), &cm::stats::SkillBonus::skill);
        auto const word = at == bonuses.end() ? 0U
                                              : std::uint32_t{static_cast<std::uint16_t>(at->temporary)} |
                                                    std::uint32_t{static_cast<std::uint16_t>(at->lasting)} << 16U;
        m.set(who, Field::PLAYER_SKILL_INFO_1_1, word, m.by(who), static_cast<std::uint16_t>((3 * place) + 2));
    });
}

// What it is now; nothing: there is no base for it.
std::optional<cm::stats::Stats> compute(MapCopy& m, entt::entity who)
{
    auto const& shared = m.shared();
    auto const* const growth = shared.tables->growth(shared.version);
    if (growth == nullptr)
        return std::nullopt;
    auto& r = m.registry();
    auto const& identity = r.get<Character>(who).identity;
    cm::stats::Character character;
    character.class_id = identity.class_id;
    character.level = std::min(level_of(m, who), growth->rates.max_level());
    auto const base = shared.base_stats()->of(identity.race, identity.class_id, character.level);
    if (!base)
        return std::nullopt;
    character.base = *base;
    character.fist_ms = static_cast<std::uint32_t>(time_of(m, Rule::combat_fist_speed).count());
    character.rune_time = shared.game.of(Rule::power_rune_time);

    auto const* const gear = r.try_get<Gear>(who);
    std::vector<cm::stats::Contribution> lines;
    std::vector<cm::stats::SkillBonus> bonuses;
    if (gear != nullptr)
        lines = gear->lines;
    auto const& auras = r.get<Auras>(who);
    character.form = fighting_form(auras.form);
    for (auto const& aura : auras.all)
    {
        auto const* const spell = spell_of(m, aura.spell);
        if (spell == nullptr || !acts(m, who, aura, *spell))
            continue;
        for (std::uint8_t i = 0; i < 3; ++i)
        {
            if ((aura.effects >> i & 1U) == 0)
                continue;
            auto const amount = std::clamp<std::int64_t>(std::int64_t{aura.amounts.at(i)} * aura.stacks, INT32_MIN, INT32_MAX);
            cm::stats::AuraEffect const effect{.spell = aura.spell, .effect = i, .type = spell->effect_aura.at(i), .misc = spell->effect_misc_value.at(i),
                .misc_b = spell->effect_misc_value_b.at(i), .amount = static_cast<std::int32_t>(amount),
                .asks_weapon = spell->equipped_item_class == static_cast<std::int8_t>(cm::stats::item_class::weapon), .attacks = attacks_for(m, who, *spell)};
            if (!cm::stats::raise_skill(effect, bonuses))
                cm::stats::aura_lines(shared.version, effect, source_of(aura, auras.form), lines);
        }
    }
    for (auto const& row : r.get<Character>(who).rows.character_spell)
        if (auto const* const spell = row.active && !row.disabled ? spell_of(m, static_cast<std::uint32_t>(row.spell_id)) : nullptr)
            for (auto const effect : spell->effect)
            {
                character.can_dual_wield |= effect == dual_wield;
                character.can_parry |= effect == parry;
                character.can_block |= effect == block;
            }
    // What was taken from its hands does nothing, nor what it knows of it.
    auto weapons = gear != nullptr ? gear->weapons : cm::stats::Worn{};
    auto const disarmed = disarmed_hands(m, who);
    for (std::size_t i = 0; i < weapons.weapons.size(); ++i)
        if ((disarmed >> i & 1U) != 0)
            weapons.weapons.at(i) = {};
    character.can_parry &= (disarmed & 1U) == 0;
    character.defense_skill = with_bonus(m, who, defense, bonuses);
    for (std::size_t i = 0; i < character.weapon_skills.size(); ++i)
        character.weapon_skills.at(i) = with_bonus(m, who, gear != nullptr && (disarmed >> i & 1U) == 0 ? gear->weapon_skills.at(i) : unarmed, bonuses);
    if (character.form.attack_time_ms != 0) // its paws
        character.weapon_skills[cm::stats::attack::main_hand] = static_cast<std::uint16_t>(5 * character.level);
    show_skill_bonuses(m, who, bonuses);
    cm::stats::Modifiers modifiers;
    modifiers.add(lines);
    auto rates = growth->rates.at(character.class_id, character.level);
    rates.avoidance = gamedata::avoidance_of(shared.tables_of_rules().avoidance, character.class_id);
    return cm::stats::compute(shared.version, rates, character, modifiers, weapons);
}

// What it has, within what it may have.
void bound(MapCopy& m, entt::entity who)
{
    if (auto const most = m.get(who, Field::UNIT_FIELD_MAXHEALTH); m.get(who, Field::UNIT_FIELD_HEALTH) > most)
        m.set(who, Field::UNIT_FIELD_HEALTH, most, m.by(who));
    for (auto const power : flowing)
        if (auto const most = power_most(m, who, power); m.get(who, pool(power)->now) > most)
            set_power(m, who, power, most);
}

// --- What comes back ---

void come_back(MapCopy& m, entt::entity who, Deadline const& /*deadline*/)
{
    m.later(m.now() + comes_back_every, who, &come_back);
    auto& regen = m.registry().get<Regen>(who);
    auto const seconds = std::chrono::duration<double>(m.now() - std::exchange(regen.last, m.now())).count();
    auto const* const stats = stats_of(m, who);
    auto const health = m.get(who, Field::UNIT_FIELD_HEALTH);
    if (stats == nullptr || health == 0 || (m.get(who, Field::PLAYER_FLAGS) & player_flag::ghost) != 0)
        return count_powers(m, who);
    auto const times = [&](Rule rule) { return m.shared().game.of(rule); };
    bool const fights = in_combat(m, who);
    if (auto const most = m.get(who, Field::UNIT_FIELD_MAXHEALTH); health < most)
    {
        auto const seat = static_cast<std::uint8_t>(m.get(who, Field::UNIT_FIELD_BYTES_1));
        auto const rate = fights ? stats->health_regen_combat : seat != 0 ? stats->health_regen_seated : stats->health_regen;
        m.set(who, Field::UNIT_FIELD_HEALTH, moved(health, most, rate * times(Rule::regen_health) * seconds, regen.health), m.by(who));
    }
    bool const slowed = regen.spell && m.now() - *regen.spell < slowed_by_a_spell(m);
    for (auto const power : flowing)
    {
        auto const its = *pool(power);
        if (client::since(link::Expansion::wotlk))
        {
            set_power(m, who, power, counted(m, who, power, its).now, true);
            continue;
        }
        auto const now = m.get(who, its.now);
        auto const most = m.get(who, its.most);
        if (auto const pace = pace_of(m, who, power, slowed); pace > 0 ? now < most : pace < 0 && now > 0)
            set_power(m, who, power, moved(now, most, pace * seconds, regen.powers.at(power)), true);
    }
}

// --- With its player ---

void enter(MapCopy& m, entt::entity who)
{
    tell_what_its_level_takes(m, who);
    if (stats_of(m, who) == nullptr)
        return; // what it begins with (Arrival.cpp)
    auto const& character = m.registry().get<Character>(who);
    auto const& sheet = character.rows.character_sheet;
    auto const most = m.get(who, Field::UNIT_FIELD_MAXHEALTH);
    auto const had = [](std::int64_t value, std::uint32_t at_most) { return static_cast<std::uint32_t>(std::clamp<std::int64_t>(value, 0, at_most)); };
    // 0: none was ever written; 1, and it never played: it was just made. The dead are another subject's.
    bool const has_some = character.progress.health > (character.progress.played_total == 0 ? 1 : 0);
    m.set(who, Field::UNIT_FIELD_HEALTH, has_some ? had(character.progress.health, most) : most, m.by(who));
    auto const mana = power_most(m, who, 0);
    m.set(who, Field::UNIT_FIELD_POWER1, sheet && sheet->mana ? had(*sheet->mana, mana) : mana, m.by(who));
    // These are lost by who leaves.
    for (auto const field : {Field::UNIT_FIELD_POWER2, Field::UNIT_FIELD_POWER4, Field::UNIT_FIELD_POWER7})
        m.set(who, field, 0, m.by(who));
}

void land(MapCopy& m, entt::entity who)
{
    m.registry().emplace<Regen>(who, Regen{.last = m.now(), .spell = {}, .counted = m.now()});
    // Not all in the same turn.
    m.later(m.now() + comes_back_every + std::chrono::milliseconds{m.ref(who).guid % 20 * 100}, who, &come_back);
}

void save(MapCopy const& m, entt::entity who, Character& to)
{
    auto& sheet = to.rows.character_sheet;
    if (!sheet || stats_of(m, who) == nullptr)
        return;
    auto const keep = [&](std::optional<std::int32_t>& row, std::uint8_t power) {
        if (power_most(m, who, power) != 0)
            row = static_cast<std::int32_t>(std::min(power_now(m, who, power), 0x7FFFFFFFU));
    };
    keep(sheet->mana, 0);
    auto const kind = power_kind(m, who);
    if (kind == 1)
        keep(sheet->rage, 1);
    if (kind == 3)
        keep(sheet->energy, 3);
    if (kind == 6 && client::since(link::Expansion::wotlk))
        keep(sheet->runic_power, 6);
}

// .level 20
void on_level(MapCopy& m, entt::entity who, Arguments& words)
{
    auto const level = words.number<std::uint32_t>();
    auto const last = gamedata::last_level(m.shared().version);
    if (!level || !words.rest().empty() || *level < 1 || *level > last)
        return system_line(m, who, std::format(".level a number from 1 to {}", last));
    set_level(m, who, static_cast<std::uint8_t>(*level));
    system_line(m, who, std::format("You are of level {}.", *level));
}

} // namespace

std::uint8_t level_of(MapCopy const& m, entt::entity who)
{
    return static_cast<std::uint8_t>(std::clamp<std::int64_t>(m.registry().get<Character>(who).progress.level, 1, 255));
}

cm::stats::Stats const* stats_of(MapCopy const& m, entt::entity who)
{
    auto const* const computed = m.registry().try_get<Computed>(who);
    return computed == nullptr ? nullptr : &computed->stats;
}

std::uint8_t attacks_for(MapCopy const& m, entt::entity who, gamedata::Spell const& spell)
{
    if (spell.equipped_item_class < 0 || (spell.equipped_item_class == 0 && spell.equipped_item_subclass == 0))
        return every_attack;
    auto const* const gear = m.registry().try_get<Gear>(who);
    if (gear == nullptr)
        return 0;
    auto const asked = spell.equipped_item_subclass != 0 ? static_cast<std::uint32_t>(spell.equipped_item_subclass) : ~0U;
    if (spell.equipped_item_class == static_cast<std::int8_t>(cm::stats::item_class::armor))
        return (gear->armour_kinds & asked) != 0 ? every_attack : std::uint8_t{0};
    std::uint8_t out = 0;
    auto const disarmed = disarmed_hands(m, who);
    if (spell.equipped_item_class == static_cast<std::int8_t>(cm::stats::item_class::weapon))
        for (std::size_t i = 0; i < gear->weapon_kinds.size(); ++i)
            if ((disarmed >> i & 1U) == 0 && (gear->weapon_kinds.at(i) & asked) != 0)
                out = static_cast<std::uint8_t>(out | 1U << i);
    return out;
}

Armed armed(MapCopy const& m, entt::entity who)
{
    namespace attack = cm::stats::attack;
    constexpr std::uint32_t shields = 1U << 6U;
    Armed out;
    out.hands[attack::main_hand].written_ms = static_cast<std::uint32_t>(time_of(m, Rule::combat_fist_speed).count());
    auto const* const auras = m.registry().try_get<Auras>(who);
    if (auto const paws = fighting_form(auras == nullptr ? std::uint8_t{0} : auras->form); paws.attack_time_ms != 0)
    {
        out.hands[attack::main_hand].written_ms = paws.attack_time_ms;
        return out;
    }
    auto const* const gear = m.registry().try_get<Gear>(who);
    if (gear == nullptr)
        return out;
    auto const disarmed = disarmed_hands(m, who);
    out.shield = (disarmed & 2U) == 0 && (gear->armour_kinds & shields) != 0;
    for (std::size_t i = 0; i < out.hands.size(); ++i)
        if (auto const& weapon = gear->weapons.weapons.at(i); weapon.delay_ms != 0 && (disarmed >> i & 1U) == 0)
            out.hands.at(i) = {.held = true, .written_ms = weapon.delay_ms, .kind = gear->weapon_kinds.at(i), .school = weapon.school, .more = gear->more.at(i)};
    return out;
}

void tell_what_its_level_takes(MapCopy& m, entt::entity who)
{
    if (auto const* const base = m.shared().base_stats())
        m.set(who, Field::PLAYER_NEXT_LEVEL_XP, base->experience(level_of(m, who)), m.by(who));
}

void recompute(MapCopy& m, entt::entity who, Outfit const& outfit)
{
    auto const& shared = m.shared();
    auto const* const growth = shared.tables->growth(shared.version);
    auto& r = m.registry();
    Gear gear;
    std::vector<WornSpell> given;
    if (growth != nullptr)
    {
        gamedata::ItemBonuses none; // without the client's data, an item still gives what it says itself
        none.version = shared.version;
        auto const& book = growth->items ? *growth->items : none;
        auto const level = level_of(m, who);
        // An heirloom has the numbers of its wearer's level.
        std::vector<cm::stats::Item> kinds;
        kinds.reserve(outfit.items.size());
        std::vector<cm::stats::WornItem> worn{outfit.items.begin(), outfit.items.end()};
        for (auto& one : worn)
            if (one.item != nullptr)
                one.item = &kinds.emplace_back(cm::stats::at_level(book, *one.item, level));
        auto const gems = cm::stats::gem_counts(book, worn);
        std::vector<cm::stats::GivenSpell> spells;
        for (auto const& one : worn)
            cm::stats::item_lines(book, one, gems, gear.lines, spells);
        for (auto const& one : spells)
            given.push_back({.source = one.slot, .spell = one.spell, .amount = one.amount});
        std::vector<cm::stats::SkillRank> ranks;
        for (auto const& row : r.get<Character>(who).rows.character_skill)
            ranks.push_back({static_cast<std::uint16_t>(row.skill_id), static_cast<std::uint16_t>(std::clamp(row.skill_value, 0, 0xFFFF))});
        for (auto const& one : cm::stats::set_spells(book, worn, ranks))
            given.push_back({.source = set_source + one.set, .spell = one.spell, .amount = 0});
        gear.weapons = cm::stats::worn_weapons(worn, outfit.ammunition);
        for (auto const& one : worn)
        {
            if (one.item == nullptr || one.broken || one.slot >= cm::stats::slot::equipment_end || one.item->item_subclass >= 32)
                continue;
            auto const kind = 1U << one.item->item_subclass;
            if (one.item->item_class == cm::stats::item_class::armor)
                gear.armour_kinds |= kind;
            else if (one.item->item_class == cm::stats::item_class::weapon && one.slot >= cm::stats::slot::main_hand && one.slot <= cm::stats::slot::ranged)
            {
                auto const hand = static_cast<std::size_t>(one.slot - cm::stats::slot::main_hand);
                gear.weapon_kinds.at(hand) = kind;
                gear.weapon_skills.at(hand) = cm::stats::weapon_skill(*one.item);
                gear.more.at(hand) = one.item->damages[1];
            }
        }
    }
    r.emplace_or_replace<Gear>(who, std::move(gear));
    wear_spells(m, who, given);
    settle(m, who);
}

void refresh_stats(MapCopy& m, entt::entity who)
{
    auto const now = compute(m, who);
    if (!now)
        return;
    count_powers(m, who);
    show_stats(m, who, *now);
    m.registry().emplace_or_replace<Computed>(who, *now);
    pace_runes(m, who, now->rune_regen);
    bound(m, who);
    swing_times_changed(m, who);
    shot_time_changed(m, who);
}

void set_level(MapCopy& m, entt::entity who, std::uint8_t level)
{
    auto& character = m.registry().get<Character>(who);
    auto& progress = character.progress;
    level = std::clamp<std::uint8_t>(level, 1, gamedata::last_level(m.shared().version));
    auto const before = level_of(m, who);
    auto const* const had = stats_of(m, who);
    auto const old = had == nullptr ? cm::stats::Stats{} : *had;
    progress.level = level;
    progress.xp = 0;
    progress.played_level = 0;
    m.set(who, Field::UNIT_FIELD_LEVEL, level, m.by(who));
    m.set(who, Field::PLAYER_XP, 0, m.by(who));
    tell_what_its_level_takes(m, who);
    skills_at_level(m, who);
    talents_at_level(m, who);
    level_passives(m, who);
    changed_worn(m, who); // an heirloom has the numbers of this level
    settle(m, who);
    if (auto const* const now = stats_of(m, who); now != nullptr && life_of(m, who) == Life::alive)
    {
        m.set(who, Field::UNIT_FIELD_HEALTH, now->max_health, m.by(who));
        m.set(who, Field::UNIT_FIELD_POWER1, now->max_mana, m.by(who));
        if (level > before)
        {
            client::LevelUp won{.level = level, .health = now->max_health - std::min(old.max_health, now->max_health)};
            won.powers[0] = now->max_mana - std::min(old.max_mana, now->max_mana);
            for (std::size_t i = 0; i < won.attributes.size(); ++i)
                won.attributes.at(i) = static_cast<std::uint32_t>(std::max(now->attributes.at(i) - old.attributes.at(i), 0));
            m.send(who, Opcode::SMSG_LEVELUP_INFO, client::write_level_up(won));
        }
    }
    changed(m, who);
}

std::uint8_t power_kind(MapCopy const& m, entt::entity who)
{
    return static_cast<std::uint8_t>(m.get(who, Field::UNIT_FIELD_BYTES_0) >> 24U);
}

std::uint32_t power_now(MapCopy const& m, entt::entity who, std::uint8_t power)
{
    auto const its = pool(power);
    return its ? counted(m, who, power, *its).now : 0;
}

void count_powers(MapCopy& m, entt::entity who)
{
    auto* const regen = client::since(link::Expansion::wotlk) ? m.registry().try_get<Regen>(who) : nullptr;
    if (regen == nullptr)
        return;
    for (auto const power : flowing)
    {
        auto const its = *pool(power);
        double const now = m.get(who, its.now);
        regen->powers.at(power) = std::clamp(regen->powers.at(power) + came(m, who, *regen, power), -now, std::max(m.get(who, its.most) - now, 0.0));
    }
    regen->counted = m.now();
}

std::uint32_t power_most(MapCopy const& m, entt::entity who, std::uint8_t power)
{
    auto const its = pool(power);
    return its ? m.get(who, its->most) : 0;
}

std::int64_t change_power(MapCopy& m, entt::entity who, std::uint8_t power, std::int64_t by)
{
    std::int64_t const before = power_now(m, who, power);
    auto const after = std::clamp<std::int64_t>(before + by, 0, power_most(m, who, power));
    set_power(m, who, power, static_cast<std::uint32_t>(after));
    return after - before;
}

void pay(MapCopy& m, entt::entity who, std::uint8_t power, std::uint32_t cost)
{
    auto const its = pool(power);
    if (!its)
        return;
    auto const has = power_now(m, who, power);
    is_now(m, who, power, *its, has - std::min(cost, has));
}

std::int64_t give_health(MapCopy& m, entt::entity who, std::int64_t more)
{
    std::int64_t const before = m.get(who, Field::UNIT_FIELD_HEALTH);
    if (life_of(m, who) != Life::alive)
        return 0;
    std::int64_t const most = std::max(m.get(who, Field::UNIT_FIELD_MAXHEALTH), 1U);
    auto const after = std::clamp<std::int64_t>(before + std::max<std::int64_t>(more, 0), 1, most);
    m.set(who, Field::UNIT_FIELD_HEALTH, static_cast<std::uint32_t>(after), m.by(who));
    return after - before;
}

void begins_a_form(MapCopy& m, entt::entity who, std::uint8_t form)
{
    auto const power = power_of_form(form);
    if (!power)
        return;
    std::int64_t kept = 0;
    if (*power == 3 && client::since(link::Expansion::wotlk))
    {
        constexpr std::array furor{17056U, 17058U, 17059U, 17060U, 17061U}; // up to so much
        for (auto const& aura : m.registry().get<Auras>(who).all)
            if (aura.origin == Aura::Origin::passive && std::ranges::contains(furor, aura.spell))
                kept = std::max<std::int64_t>(kept, aura.amounts[0]);
    }
    if (std::int64_t const has = power_now(m, who, *power); has > kept)
        change_power(m, who, *power, kept - has);
}

void spent_mana(MapCopy& m, entt::entity who)
{
    count_powers(m, who);
    if (auto* const regen = m.registry().try_get<Regen>(who))
        regen->spell = m.now();
}

void stats(Subjects& to)
{
    to.carries<Computed>();
    to.carries<Gear>();
    to.lands(&land);
    to.saves(&save);
    to.command({"level", &on_level});
}

void vitals(Subjects& to)
{
    to.enters(&enter); // once its auras are there: they make its characteristics
}

} // namespace cm::map::world
