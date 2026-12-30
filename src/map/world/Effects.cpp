// SPDX-License-Identifier: MIT
#include "map/world/Effects.h"

#include "game/client/packets/Vitals.h"
#include "game/spells/Attributes.h"
#include "game/spells/Targets.h"
#include "map/world/AuraRules.h"
#include "map/world/Auras.h"
#include "map/world/Book.h"
#include "map/world/Death.h"
#include "map/world/Duels.h"
#include "map/world/Shared.h"
#include "map/world/Sight.h"
#include "map/world/Stats.h"
#include "map/world/Talents.h"
#include "map/world/Travel.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace cm::map::world
{

using client::Field;
using client::Opcode;
using spells::Op;

namespace
{

constexpr std::uint32_t slowest_ms = 3500; // the cast that takes all of the healing power
constexpr std::uint32_t quickest_ms = 1500;
constexpr std::uint32_t longest_ms = 15000; // likewise, of what heals for a time
constexpr float critical_heal = 1.5F;

float roll(MapCopy& m)
{
    auto& context = m.registry().ctx();
    auto* const dice = context.find<Dice>();
    return (dice != nullptr ? *dice : context.emplace<Dice>()).roll();
}

// What its healing power adds to one heal, or to one tick of `ticks`.
double healing_bonus(MapCopy const& m, Doing const& doing, std::size_t effect, std::uint32_t ticks)
{
    auto const* const stats = stats_of(m, doing.caster);
    if (stats == nullptr || stats->healing <= 0)
        return 0;
    double part = doing.spell.effect_bonus_coefficient.at(effect); // 3.3.5a's own, for one tick
    if (part == 0)
    {
        auto const& data = magic(m)->spells;
        spells::Caster plain; // without talents nor haste
        plain.level = doing.how.level;
        if (ticks == 0)
            part = static_cast<double>(std::clamp(spells::cast_time(data, doing.spell, plain), quickest_ms, slowest_ms)) / slowest_ms;
        else
            part = static_cast<double>(std::min(spells::duration(data, doing.spell, plain).value_or(longest_ms), longest_ms)) / longest_ms / ticks;
    }
    return part * stats->healing;
}

std::int32_t amount_of(MapCopy& m, Doing const& doing, std::size_t effect)
{
    return spells::amount(doing.spell, effect, doing.how).at(roll(m));
}

double modified(Doing const& doing, Op op, double value)
{
    return doing.how.modifiers == nullptr ? value : doing.how.modifiers->apply(doing.spell, op, value);
}

void heal(MapCopy& m, Doing const& doing, entt::entity on, std::int64_t amount, bool may_be_critical)
{
    bool critical = false;
    if (auto const* const stats = may_be_critical ? stats_of(m, doing.caster) : nullptr)
    {
        std::size_t school = 0;
        for (auto schools = spells::schools_of(doing.spell); schools > 1; schools = static_cast<std::uint8_t>(schools >> 1U))
            ++school;
        critical = roll(m) * 100 < modified(doing, Op::critical_chance, static_cast<double>(stats->spell_crit.at(std::min<std::size_t>(school, 6)).value));
    }
    if (critical)
        amount = static_cast<std::int64_t>(static_cast<double>(amount) * critical_heal);
    amount = std::max<std::int64_t>(amount, 0);
    auto const healed = change_health(m, on, amount);
    client::Gain const gain{.target = m.ref(on).guid, .caster = m.ref(doing.caster).guid, .spell = doing.spell.id, .amount = static_cast<std::uint32_t>(amount),
        .too_much = static_cast<std::uint32_t>(amount - healed)};
    m.send(watchers(m, on, true), Opcode::SMSG_SPELLHEALLOG, client::write_heal_log(gain, critical));
}

void energize(MapCopy& m, Doing const& doing, entt::entity on, std::uint8_t power, std::int64_t amount)
{
    if (power_most(m, on, power) == 0)
        return;
    amount = std::max<std::int64_t>(amount, 0);
    change_power(m, on, power, amount);
    client::Gain const gain{.target = m.ref(on).guid, .caster = m.ref(doing.caster).guid, .spell = doing.spell.id, .amount = static_cast<std::uint32_t>(amount)};
    m.send(watchers(m, on, true), Opcode::SMSG_SPELLENERGIZELOG, client::write_energize_log(gain, power));
}

void put(MapCopy& m, Doing const& doing, entt::entity on, std::uint8_t effects)
{
    auto const& data = magic(m)->spells;
    AuraCast cast{.spell = doing.spell, .caster = m.ref(doing.caster).guid, .level = level_of(m, doing.caster), .effects = effects,
        .harmful = !is_helpful(doing.spell)};
    auto const lasts = spells::duration(data, doing.spell, doing.how);
    if (lasts)
        cast.lasts = std::chrono::milliseconds{*lasts};
    for (std::size_t i = 0; i < 3; ++i)
    {
        if ((effects >> i & 1U) == 0)
            continue;
        auto const kind = doing.spell.effect_aura.at(i);
        cast.periods.at(i) = spells::period(doing.spell, i, doing.how);
        double amount = amount_of(m, doing, i);
        if (kind == aura_kind::heals)
        {
            auto const ticks = lasts && cast.periods.at(i) != 0 ? std::max(*lasts / cast.periods.at(i), 1U) : 1U;
            amount = modified(doing, Op::periodic_damage, amount + healing_bonus(m, doing, i, ticks));
        }
        cast.amounts.at(i) = static_cast<std::int32_t>(std::lround(amount));
    }
    put_aura(m, on, cast);
}

void do_one(MapCopy& m, Doing const& doing, entt::entity on, std::size_t i)
{
    auto const& spell = doing.spell;
    auto const power = static_cast<std::uint8_t>(std::clamp(spell.effect_misc_value.at(i), 0, 6));
    switch (spell.effect.at(i))
    {
    case spell_effect::heal:
        return heal(m, doing, on, std::llround(modified(doing, Op::damage, amount_of(m, doing, i) + healing_bonus(m, doing, i, 0))), true);
    case spell_effect::heal_as_much_as_mine: return heal(m, doing, on, m.get(doing.caster, Field::UNIT_FIELD_MAXHEALTH), false);
    case spell_effect::heal_a_part:
        return heal(m, doing, on, std::int64_t{m.get(on, Field::UNIT_FIELD_MAXHEALTH)} * amount_of(m, doing, i) / 100, false);
    case spell_effect::energize: return energize(m, doing, on, power, amount_of(m, doing, i));
    case spell_effect::energize_a_part:
        return energize(m, doing, on, power, std::int64_t{power_most(m, on, power)} * amount_of(m, doing, i) / 100);
    case spell_effect::raise:
    case spell_effect::raise_a_part: return offer_life(m, doing.caster, on, spell, i, amount_of(m, doing, i));
    case spell_effect::glyph: return put_glyph(m, on, static_cast<std::uint32_t>(spell.effect_misc_value.at(i)), doing.socket);
    case spell_effect::sets_of_talents: return give_sets(m, on, static_cast<std::uint8_t>(std::clamp(amount_of(m, doing, i), 0, 255)));
    case spell_effect::set_of_talents: return use_set(m, on, static_cast<std::uint8_t>(std::clamp(amount_of(m, doing, i) - 1, 0, 255)));
    case spell_effect::duel: return ask_for_a_duel(m, doing.caster, on);
    case spell_effect::learn: learn(m, on, static_cast<std::uint32_t>(spell.effect_trigger_spell.at(i))); return;
    default: return;
    }
}

} // namespace

bool is_done_here(gamedata::Spell const& spell, std::size_t effect) noexcept
{
    constexpr std::uint32_t hearthstone = 8690; // its script does nothing that shows
    switch (spell.effect.at(effect))
    {
    case 0:
    case spell_effect::aura:
    case spell_effect::heal:
    case spell_effect::energize:
    case spell_effect::learn:
    case spell_effect::raise:
    case spell_effect::raise_a_part:
    case spell_effect::glyph:
    case spell_effect::duel:
    case spell_effect::sets_of_talents:
    case spell_effect::set_of_talents:
    case spell_effect::heal_as_much_as_mine:
    case spell_effect::heal_a_part:
    case spell_effect::energize_a_part: return true;
    case spell_effect::teleport: return spell.implicit_target_a.at(effect) == home || spell.implicit_target_b.at(effect) == home;
    case spell_effect::script: return spell.id == hearthstone;
    default: return false;
    }
}

bool has_a_home(MapCopy const& m, entt::entity who)
{
    auto const& sheet = m.registry().get<Character>(who).rows.character_sheet;
    return sheet && sheet->home_map_id && sheet->home_x && sheet->home_y && sheet->home_z;
}

void go_home(MapCopy& m, entt::entity who)
{
    auto const& sheet = *m.registry().get<Character>(who).rows.character_sheet;
    send_to(m, who, {.map = static_cast<std::uint32_t>(*sheet.home_map_id),
                        .place = {static_cast<float>(*sheet.home_x), static_cast<float>(*sheet.home_y), static_cast<float>(*sheet.home_z), m.place(who).orientation}});
}

void do_effects(MapCopy& m, Doing const& doing, bool on_the_other)
{
    if (on_the_other && !doing.on_unit)
        return;
    auto const& spell = doing.spell;
    auto const reach = spells::reach_of(spell, doing.on_unit);
    auto const who = on_the_other ? doing.target : doing.caster;
    auto const its = on_the_other ? reach.target : reach.caster;
    std::uint8_t auras = 0;
    for (std::size_t i = 0; i < 3; ++i)
    {
        if ((its >> i & 1U) == 0)
            continue;
        if (spell.effect.at(i) == spell_effect::aura)
            auras = static_cast<std::uint8_t>(auras | 1U << i);
        else
            do_one(m, doing, who, i);
    }
    if (auras == 0)
        return;
    put(m, doing, who, auras);
    settle(m, who);
}

} // namespace cm::map::world
