// SPDX-License-Identifier: MIT
#include "game/spells/Formulas.h"

#include <algorithm>
#include <cmath>

namespace cm::spells
{

namespace
{

constexpr std::int32_t shot_ms = 500; // to aim: every shot of the ranged weapon takes it, unless its row is far below 0
constexpr std::uint32_t global_category = 133;
constexpr std::int32_t global_ms = 1500;
constexpr std::int32_t global_least_ms = 1000;
constexpr float melee_least = 5;
constexpr float melee_more = 4.0F / 3.0F;
constexpr float run_leeway = 8.0F / 3.0F;
constexpr std::uint8_t defense_melee = 2;
constexpr std::uint8_t defense_ranged = 3;

template <class T>
T modified(gamedata::Spell const& spell, Caster const& caster, Op op, T value)
{
    return caster.modifiers != nullptr ? caster.modifiers->apply(spell, op, value) : value;
}

// To the nearest, as the official servers do: 1,500 at a speed of 1 / 1.15 is 1,304; 3,000 is 2,609.
std::int32_t hasted(std::int32_t ms, float speed) noexcept
{
    if (speed == 1.0F || !(speed > 0))
        return ms;
    return static_cast<std::int32_t>(std::lrint(static_cast<double>(ms) * static_cast<double>(speed)));
}

// A duration, a period that haste makes shorter. Not those of a ritual, whose object stays its own time.
constexpr std::uint8_t effect_ritual_object = 50;
bool hasted_with_time(gamedata::Spell const& spell) noexcept
{
    return (spell.attributes_ex_e & attribute_ex_e::hasted_duration) != 0 &&
           (spell.attributes_ex_c & attribute_ex_c::no_modifiers) == 0 && !has_effect(spell, effect_ritual_object);
}

std::int32_t levels_above(gamedata::Spell const& spell, Caster const& caster) noexcept
{
    return static_cast<std::int32_t>(caster.level) - static_cast<std::int32_t>(spell.base_level);
}

} // namespace

std::uint32_t spell_level(gamedata::Spell const& spell, std::uint32_t caster_level, std::optional<std::uint32_t> skill) noexcept
{
    auto const level = skill ? *skill / 5 : caster_level;
    return spell.max_level > 0 ? std::min<std::uint32_t>(level, spell.max_level) : level;
}

std::optional<std::uint32_t> skill_of(gamedata::SpellData const& data, std::uint32_t spell, std::uint8_t race, std::uint8_t class_id)
{
    auto const has = [](std::uint32_t mask, std::uint8_t which) {
        return mask == 0 || (which >= 1 && which <= 32 && (mask >> (which - 1U) & 1U) != 0);
    };
    for (auto const* const ability : data.abilities_of(spell))
        if (has(ability->races, race) && has(ability->classes, class_id))
            return ability->skill;
    return std::nullopt;
}

std::uint32_t cast_time(gamedata::SpellData const& data, gamedata::Spell const& spell, Caster const& caster)
{
    auto const* const row = data.cast_times.find(spell.casting_time_index);
    if (row == nullptr)
        return 0;
    auto time = row->base;
    if (row->per_level != 0)
        time = std::max(time + row->per_level * levels_above(spell, caster), row->minimum);
    if (time < 0)
        return 0;
    time = modified(spell, caster, Op::cast_time, time);
    bool const shot = (spell.attributes & attribute::ranged_slot) != 0;
    if (shot)
        time = hasted(std::max(time, 0) + shot_ms, caster.ranged_speed);
    else if ((spell.attributes & (attribute::ability | attribute::trade_skill)) == 0 &&
             (spell.attributes_ex_c & attribute_ex_c::no_modifiers) == 0)
        time = hasted(time, caster.cast_speed);
    return static_cast<std::uint32_t>(std::max(time, 0));
}

std::optional<std::uint32_t> duration(gamedata::SpellData const& data, gamedata::Spell const& spell, Caster const& caster)
{
    auto const* const row = data.durations.find(spell.duration_index);
    if (row == nullptr)
        return is_passive(spell) ? std::nullopt : std::optional{0U};
    if (row->base == -1)
        return std::nullopt;
    auto time = row->base;
    if (row->per_level != 0)
        time = static_cast<std::int32_t>(std::min<std::int64_t>(
            time + std::int64_t{row->per_level} * levels_above(spell, caster), row->most));
    else if ((spell.attributes_ex & attribute_ex::finishing) != 0 && row->most > row->base)
        time += (row->most - row->base) * std::min<std::int32_t>(caster.combo_points, 5) / 5;
    time = modified(spell, caster, Op::duration, time);
    if (hasted_with_time(spell))
        time = hasted(time, caster.cast_speed);
    return static_cast<std::uint32_t>(std::max(time, 0));
}

std::uint32_t period(gamedata::Spell const& spell, std::size_t effect, Caster const& caster)
{
    auto time = modified(spell, caster, Op::period, static_cast<std::int32_t>(spell.effect_aura_period[effect]));
    if (hasted_with_time(spell))
        time = hasted(time, caster.cast_speed);
    return static_cast<std::uint32_t>(std::max(time, 0));
}

Recovery recovery(gamedata::SpellData const& data, gamedata::Spell const& spell, Caster const& caster, ItemRecovery const& item)
{
    Recovery out;
    out.on_event = (spell.attributes & attribute::recovery_on_event) != 0;
    out.category = item.category != 0 ? item.category : spell.category;
    auto own = item.spell_ms >= 0 ? item.spell_ms : static_cast<std::int32_t>(spell.recovery_time);
    auto shared = item.category_ms >= 0 ? item.category_ms : static_cast<std::int32_t>(spell.category_recovery_time);
    if (auto const* const category = data.categories.find(out.category))
    {
        out.every_spell = (category->flags & gamedata::SpellCategory::every_spell) != 0;
        out.after_combat = (category->flags & gamedata::SpellCategory::after_combat) != 0;
        out.on_event = out.on_event || out.after_combat;
        if ((category->flags & gamedata::SpellCategory::by_weapon_speed) != 0)
            shared = static_cast<std::int32_t>(std::int64_t{shared} * caster.ranged_weapon_ms / 1000);
    }
    // A shot waits for the next one.
    if ((spell.attributes & attribute::ranged_slot) != 0 && (spell.attributes_ex_b & attribute_ex_b::keeps_attack_timers) == 0)
        own += static_cast<std::int32_t>(caster.ranged_attack_ms);
    if (own > 0)
        own = modified(spell, caster, Op::recovery, own);
    if (shared > 0 && (spell.attributes_ex_f & attribute_ex_f::category_not_modified) == 0)
        shared = modified(spell, caster, Op::recovery, shared);
    out.spell_ms = static_cast<std::uint32_t>(std::max(own, 0));
    out.category_ms = out.category != 0 ? static_cast<std::uint32_t>(std::max(shared, 0)) : 0;

    out.global_category = spell.start_recovery_category;
    auto global = static_cast<std::int32_t>(spell.start_recovery_time);
    if (global > 0)
    {
        bool const normal = out.global_category == global_category && global == global_ms;
        // Haste makes it shorter, for spells alone, down to a second. Not in 1.12.1, which has no haste rating.
        if (normal && data.version >= link::Expansion::tbc &&
            (spell.attributes & (attribute::ranged_slot | attribute::ability)) == 0 && spell.defense_type != defense_melee &&
            spell.defense_type != defense_ranged)
            global = std::clamp(static_cast<std::int32_t>(static_cast<float>(global) * caster.cast_speed), global_least_ms, global_ms);
        // After it, as the client counts: a talent may go under the second.
        global = modified(spell, caster, Op::global_recovery, global);
    }
    out.global_ms = static_cast<std::uint32_t>(std::max(global, 0));
    return out;
}

Cost cost(gamedata::SpellData const& data, gamedata::Spell const& spell, Caster const& caster, Powers const& powers)
{
    Cost out;
    out.power = spell.power_type;
    if (auto const* const runes = spell.rune_cost != 0 ? data.rune_costs.find(spell.rune_cost) : nullptr)
    {
        // A modifier of a cost makes a rune free or leaves it: there is no half of one.
        bool const free = modified(spell, caster, Op::cost, 10'000) <= 0;
        if (!free)
            out.runes = {static_cast<std::uint8_t>(runes->blood), static_cast<std::uint8_t>(runes->unholy),
                         static_cast<std::uint8_t>(runes->frost)};
        out.runic_power_won = runes->runic_power;
    }
    bool const of_health = spell.power_type == power::health;
    auto const which = static_cast<std::size_t>(spell.power_type);
    if (!of_health && (spell.power_type < 0 || which >= powers.now.size() || spell.power_type == power::rune))
        return out;
    if ((spell.attributes_ex & attribute_ex::all_power) != 0)
    {
        out.amount = of_health ? powers.health : powers.now[which];
        return out;
    }

    auto amount = static_cast<std::int64_t>(spell.mana_cost);
    if (spell.mana_cost_per_level != 0)
        amount += std::int64_t{spell.mana_cost_per_level} * levels_above(spell, caster);
    auto const whole = [&]() -> std::int64_t {
        switch (spell.power_type)
        {
        case power::health: return powers.base_health;
        case power::mana: return powers.base_mana;
        case power::rage: return 1000;
        case power::focus:
        case power::energy: return 100;
        default: return 0;
        }
    }();
    amount += whole * spell.mana_cost_pct / 100;
    if ((spell.attributes_ex_d & attribute_ex_d::weapon_speed_cost) != 0)
        amount += powers.weapon_ms / 100;
    float multiplied = 1;
    for (std::size_t school = 0; school < powers.cost_added.size(); ++school)
        if ((schools_of(spell) >> school & 1U) != 0)
        {
            amount += powers.cost_added[school];
            multiplied += powers.cost_multiplied[school];
        }
    constexpr double most = 1e9;
    auto total = static_cast<std::int32_t>(
        std::lrint(std::clamp(static_cast<double>(amount) * static_cast<double>(multiplied), -most, most)));
    total = modified(spell, caster, Op::cost, total);
    out.amount = static_cast<std::uint32_t>(std::max(total, 0));
    return out;
}

std::optional<std::uint8_t> choose_runes(Runes const& runes, std::array<std::uint8_t, 3> const& asked) noexcept
{
    auto left = asked;
    std::uint8_t taken = 0;
    for (std::size_t i = 0; i < runes.size(); ++i)
        if (runes[i].ready && runes[i].kind < left.size() && left[runes[i].kind] > 0)
        {
            --left[runes[i].kind];
            taken = static_cast<std::uint8_t>(taken | 1U << i);
        }
    auto lacking = left[0] + left[1] + left[2];
    // Among the death runes, those whose place is of a kind asked go first: they are the ones that would come back as it.
    for (bool const own_place : {true, false})
        for (std::size_t i = 0; i < runes.size() && lacking > 0; ++i)
        {
            auto const place = i / 2; // two of blood, two of unholy, two of frost
            if (!runes[i].ready || runes[i].kind != Rune::death || (taken >> i & 1U) != 0 || (own_place && left[place] == 0))
                continue;
            if (own_place)
                --left[place];
            taken = static_cast<std::uint8_t>(taken | 1U << i);
            --lacking;
        }
    return lacking > 0 ? std::nullopt : std::optional{taken};
}

Range range(gamedata::SpellData const& data, gamedata::Spell const& spell, Caster const& caster, Aim const& aim)
{
    Range out;
    float more = 0;
    if (is_next_swing(spell)) // the swing itself will tell
        return {0, 100};
    auto const* const row = data.ranges.find(spell.range_index);
    bool melee = false;
    if (row != nullptr)
    {
        melee = (row->flags & gamedata::SpellRange::melee) != 0;
        bool const ranged = (row->flags & gamedata::SpellRange::ranged) != 0;
        auto const arms = std::max(melee_least, aim.caster_reach + aim.target_reach.value_or(aim.caster_reach) + melee_more);
        if (melee)
            more = arms;
        else
        {
            out.least = aim.friendly ? row->least_friend : row->least;
            out.most = aim.friendly ? row->most_friend : row->most;
            if (ranged)
                out.least += arms;
            if (aim.target_reach)
            {
                more = aim.caster_reach + *aim.target_reach;
                if (out.least > 0 && !ranged)
                    out.least += more;
            }
        }
    }
    if (aim.both_run && aim.target_reach && (melee || aim.target_is_player))
        more += run_leeway;
    if ((spell.attributes & attribute::ranged_slot) != 0)
        out.most *= aim.ranged_weapon / 100;
    out.most = static_cast<float>(modified(spell, caster, Op::range, double{out.most})) + more;
    return out;
}

float range_leeway(gamedata::SpellData const& data, gamedata::Spell const& spell, Range const& range) noexcept
{
    auto const* const row = data.ranges.find(spell.range_index);
    if (row == nullptr || (row->flags & gamedata::SpellRange::melee) != 0)
        return 0;
    return std::min(3.0F, range.most * 0.1F);
}

float radius(gamedata::SpellData const& data, gamedata::Spell const& spell, std::size_t effect, Caster const& caster)
{
    auto const* const row = data.radii.find(spell.effect_radius_index[effect]);
    if (row == nullptr)
        return 0;
    auto wide = row->base;
    if (row->per_level != 0)
        wide = std::min(wide + row->per_level * static_cast<float>(caster.level), row->most);
    return std::max(0.0F, static_cast<float>(modified(spell, caster, Op::radius, double{wide})));
}

std::int32_t Amount::at(float roll) const noexcept
{
    auto const steps = std::floor(most - least);
    auto const step = std::min(steps, std::floor((steps + 1) * std::clamp(static_cast<double>(roll), 0.0, 1.0)));
    return static_cast<std::int32_t>(std::clamp(least + step, -2147483647.0, 2147483647.0));
}

Amount amount(gamedata::Spell const& spell, std::size_t effect, Caster const& caster)
{
    auto const above = std::max(0, levels_above(spell, caster));
    auto const sides = static_cast<std::int64_t>(spell.effect_die_sides[effect]);
    auto const dice = std::int64_t{spell.effect_dice_per_level[effect]} * above + spell.effect_base_dice[effect];
    double least = spell.effect_base_points[effect];
    double most = least;
    if (sides != 0)
    {
        least += static_cast<double>(sides > 0 ? dice : dice * sides);
        most += static_cast<double>(sides > 0 ? dice * sides : dice);
    }
    auto more = static_cast<double>(spell.effect_real_points_per_level[effect]) * above;
    // Points for each combo point: only those of the finishing moves are spent.
    more += static_cast<double>(spell.effect_points_per_combo[effect]) * std::min<int>(caster.combo_points, 5);
    Amount out{least + more, most + more};
    if (caster.modifiers != nullptr)
        for (auto const op : amount_ops(caster.modifiers->version(), spell, effect))
            if (op)
                for (auto* const value : {&out.least, &out.most})
                    *value = caster.modifiers->apply(spell, *op, *value);
    return out;
}

std::array<std::optional<Op>, 3> amount_ops(link::Expansion version, gamedata::Spell const& spell, std::size_t effect) noexcept
{
    std::array<std::optional<Op>, 3> out{Op::every_effect, std::nullopt, std::nullopt};
    auto const aura = spell.effect_aura[effect];
    if (version >= link::Expansion::tbc)
        out[1] = std::array{Op::effect_1, Op::effect_2, Op::effect_3}[effect];
    else
        switch (aura)
        {
        case 31: // faster, slower, on foot, mounted, in the water, always, whatever else does
        case 32:
        case 33:
        case 58:
        case 129:
        case 130:
        case 171:
        case 172: out[1] = Op::speed; break;
        case 65: out[1] = Op::casting_speed; break;
        case 99: out[1] = Op::attack_power; break;
        case 138: out[1] = Op::melee_haste; break;
        default: break;
        }
    if (aura == 10 || aura == 103 || aura == 183)
        out[2] = Op::threat;
    return out;
}

std::uint32_t charges(gamedata::Spell const& spell, Caster const& caster)
{
    if (spell.proc_charges == 0)
        return 0;
    return static_cast<std::uint32_t>(std::max(modified(spell, caster, Op::charges, static_cast<std::int32_t>(spell.proc_charges)), 0));
}

double power_part(gamedata::Spell const& spell, Caster const& caster, double part)
{
    if (caster.modifiers == nullptr || caster.modifiers->version() < link::Expansion::tbc)
        return part;
    return std::max(caster.modifiers->apply(spell, Op::bonus_damage, part * 100) / 100, 0.0);
}

std::uint32_t chain_targets(gamedata::Spell const& spell, std::size_t effect, Caster const& caster)
{
    auto const count = modified(spell, caster, Op::jumps, static_cast<std::int32_t>(spell.effect_chain_targets[effect]));
    return static_cast<std::uint32_t>(std::max(count, 0));
}

} // namespace cm::spells
