// SPDX-License-Identifier: MIT
#include "map/world/Ticks.h"

#include "game/client/packets/Combat.h"
#include "game/client/packets/Dispels.h"
#include "game/client/packets/Vitals.h"
#include "game/spells/Attributes.h"
#include "map/world/AuraRules.h"
#include "map/world/Death.h"
#include "map/world/Happenings.h"
#include "map/world/Immunities.h"
#include "map/world/Shared.h"
#include "map/world/Sight.h"
#include "map/world/SpellDamage.h"
#include "map/world/SpellModifiers.h"
#include "map/world/Spells.h"
#include "map/world/Stats.h"

#include <algorithm>

namespace cm::map::world
{

using client::Field;
using client::Opcode;

namespace
{

struct Tick
{
    entt::entity on = entt::null;
    entt::entity by = entt::null; // nobody: it is gone
    Aura const& aura;
    gamedata::Spell const& spell;
    std::size_t effect = 0;
    std::uint16_t kind = 0;
    std::int64_t amount = 0; // of all its stacks
};

client::Gain gain_of(MapCopy const& m, Tick const& it)
{
    return {.target = m.ref(it.on).guid, .caster = it.aura.caster, .spell = it.aura.spell};
}

std::int64_t part_of(std::uint32_t most, std::int64_t percent)
{
    return static_cast<std::int64_t>(most) * percent / 100;
}

// All the ticks of a channel are of one cast; those of another aura, each by itself.
FromCast from_cast_of(MapCopy const& m, Tick const& it)
{
    auto const period = it.aura.periods.at(it.effect);
    if (!spells::is_channelled(it.spell) || period == 0 || !it.aura.lasts)
        return {};
    constexpr std::uint32_t apart = 0x80000000; // from the numbers of the casts
    return {.number = apart | (static_cast<std::uint32_t>(m.ref(it.on).guid) * 2654435761U ^ it.aura.id),
        .shares = static_cast<std::uint8_t>(std::clamp<std::int64_t>(it.aura.lasts->count() / period, 1, 255))};
}

Taken take(MapCopy& m, Tick const& it, double amount)
{
    bool const drains = it.kind == aura_kind::drains;
    if (immune_to_damage(m, it.on, spells::schools_of(it.spell), &it.spell)) // said by its number: who cast it may be gone
    {
        m.send(watchers(m, it.on, true), Opcode::SMSG_SPELLORDAMAGE_IMMUNE,
            client::write_immune({.caster = it.aura.caster, .target = m.ref(it.on).guid, .spell = it.spell.id, .tick = true}));
        return {};
    }
    return harm(m, {.spell = it.spell, .by = it.by, .on = it.on, .level = it.aura.level, .amount = std::max(amount, 0.0), .critical = is_critical_tick(m, it.by, it.on, it.spell), .tick = true, .from = from_cast_of(m, it)},
        [&](MapCopy& on, Hit const& hit, Taken const& taken) {
            if (!taken.landed)
                return;
            client::SpellDamage const told{.target = on.ref(it.on).guid, .caster = it.aura.caster, .spell = hit.spell, .damage = hit.damage, .overkill = taken.too_much, .schools = hit.schools,
                .absorbed = hit.absorbed, .resisted = hit.resisted, .tick = true, .flags = hit.critical ? client::spell_damage_flag::critical : 0U};
            // What drains is told as a blow, but for a word.
            on.send(watchers(on, it.on, true), drains ? Opcode::SMSG_SPELLNONMELEEDAMAGELOG : Opcode::SMSG_PERIODICAURALOG,
                drains ? client::write_spell_damage(told) : client::write_periodic_damage_log(told, it.kind));
        });
}

// To who cast it, what its target lost, or a part of it.
void drain(MapCopy& m, Tick const& it)
{
    if (it.by == entt::null || life_of(m, it.by) != Life::alive)
        return;
    auto const lost = take(m, it, static_cast<double>(it.amount)).lost;
    auto part = it.spell.effect_amplitude.at(it.effect) > 0 ? static_cast<double>(it.spell.effect_amplitude.at(it.effect)) : 1.0;
    if (auto const* const modifiers = modifiers_of(m, it.by))
        part = modifiers->apply(it.spell, spells::Op::value_factor, part);
    auto const heal = static_cast<std::int64_t>(healing_taken(m, it.by, lost * part));
    if (heal <= 0)
        return;
    auto const healed = give_health(m, it.by, heal);
    m.send(watchers(m, it.by, true), Opcode::SMSG_SPELLHEALLOG,
        client::write_heal_log({.target = it.aura.caster, .caster = it.aura.caster, .spell = it.spell.id, .amount = static_cast<std::uint32_t>(heal),
                                   .too_much = static_cast<std::uint32_t>(heal - healed)},
            false));
}

void heal(MapCopy& m, Tick const& it, std::int64_t amount)
{
    bool const critical = is_critical_tick(m, it.by, entt::null, it.spell);
    auto const whole = static_cast<double>(std::max<std::int64_t>(amount, 0)) * (critical ? m.shared().game.of(rules::Rule::combat_critical_heal) : 1);
    auto const healed = static_cast<std::int64_t>(healing_taken(m, it.on, whole));
    auto gain = gain_of(m, it);
    gain.amount = static_cast<std::uint32_t>(healed);
    gain.too_much = static_cast<std::uint32_t>(healed - give_health(m, it.on, healed));
    m.send(watchers(m, it.on, true), Opcode::SMSG_PERIODICAURALOG, client::write_periodic_heal_log(gain, it.kind, critical));
    happened(m, SpellLanded{.by = it.by == entt::null ? EntityRef{} : m.ref(it.by), .on = m.ref(it.on), .spell = it.spell.id, .healed = gain.amount,
        .gained = gain.amount - gain.too_much, .critical = critical, .tick = true, .from = from_cast_of(m, it)});
}

void give(MapCopy& m, Tick const& it, std::uint8_t power, std::int64_t amount)
{
    if (power_most(m, it.on, power) == 0)
        return;
    amount = std::max<std::int64_t>(amount, 0);
    change_power(m, it.on, power, amount);
    auto gain = gain_of(m, it);
    gain.amount = static_cast<std::uint32_t>(amount);
    m.send(watchers(m, it.on, true), Opcode::SMSG_PERIODICAURALOG, client::write_periodic_energize_log(gain, it.kind, power));
}

} // namespace

void tick(MapCopy& m, entt::entity who, Aura const& aura, gamedata::Spell const& spell, std::size_t effect)
{
    if (life_of(m, who) != Life::alive)
        return;
    Tick const it{.on = who, .by = m.find(aura.caster), .aura = aura, .spell = spell, .effect = effect, .kind = spell.effect_aura.at(effect),
        .amount = std::int64_t{aura.amounts.at(effect)} * aura.stacks};
    constexpr std::uint8_t mana = 0;
    switch (it.kind)
    {
    case aura_kind::harms: take(m, it, static_cast<double>(it.amount)); return;
    case aura_kind::harms_a_part: take(m, it, static_cast<double>(part_of(m.get(who, Field::UNIT_FIELD_MAXHEALTH), it.amount))); return;
    case aura_kind::drains: return drain(m, it);
    case aura_kind::triggers:
        if (it.by != entt::null)
            cast_by_a_spell(m, it.by, static_cast<std::uint32_t>(spell.effect_trigger_spell.at(effect)), who);
        return;
    case aura_kind::heals: return heal(m, it, it.amount);
    case aura_kind::heals_a_part: return heal(m, it, part_of(m.get(who, Field::UNIT_FIELD_MAXHEALTH), it.amount));
    case aura_kind::gives_power: return give(m, it, static_cast<std::uint8_t>(std::clamp(spell.effect_misc_value.at(effect), 0, 6)), it.amount);
    case aura_kind::gives_a_part_of_mana: return give(m, it, mana, part_of(power_most(m, who, mana), it.amount));
    default: return;
    }
}

} // namespace cm::map::world
