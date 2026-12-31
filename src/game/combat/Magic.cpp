// SPDX-License-Identifier: MIT
#include "game/combat/Magic.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace cm::combat
{

namespace
{

constexpr double base_miss = 4;
constexpr double most_resisted = 0.75;
constexpr std::int32_t skill_a_level = 5;

constexpr std::uint8_t by_magic = 1; // Spell::defense_type
constexpr std::uint8_t by_melee = 2;
constexpr std::uint8_t by_range = 3;

constexpr std::uint32_t no_immunity = 0x20000000;       // attributes
constexpr std::uint32_t no_avoidance = 0x00000040;      // attributes_ex_c
constexpr std::uint32_t hits_always = 0x00040000;       // attributes_ex_c
constexpr std::uint32_t no_share_resisted = 0x00800000; // attributes_ex_e, since 2.4.3

double percent(double value) noexcept
{
    return std::clamp(value, 0.0, 100.0);
}

// 3.3.5a: the resistance that halves the damage of a caster of this level. Read from 52 to 83: 125 up to 65, 190 at 72, 242 at 75, 400 at 81, 480 at 83.
double halving_resistance(std::int32_t level) noexcept
{
    constexpr double at_70 = 155;
    constexpr double a_level = 1.091;
    return std::max(level * 2.0, at_70 * std::pow(a_level, level - 70));
}

constexpr double step_of(Expansion version) noexcept
{
    return version < Expansion::wotlk ? 0.25 : 0.1;
}

// How likely a step is: half for the average itself, less and less on both sides, up to two steps away. Near the ends, the end takes what would be beyond.
double likely(double share, double average, double step) noexcept
{
    auto const half = [&] { return std::max(0.0, 0.5 - (std::abs(share - average) / step / 4)); };
    auto const by_an_end = [&](double from_end, double end) { // both counted from the end
        auto const steps = end / step;
        if (from_end < step / 2)
            return 1 - (steps * 0.75);
        return steps * (from_end < step * 1.5 ? 0.5 : from_end < step * 2.5 ? 0.25 : 0.0);
    };
    if (average < step)
        return by_an_end(share, average);
    if (average > 1 - step)
        return by_an_end(1 - share, 1 - average);
    return half();
}

bool does_damage(gamedata::Spell const& spell, std::size_t effect) noexcept
{
    switch (spell.effect[effect])
    {
    case 2:   // damage
    case 9:   // of health it takes
    case 17:  // of the weapon, in its four ways
    case 31:
    case 58:
    case 62: // the mana it burns
    case 121: return true;
    default: break;
    }
    return spell.effect_aura[effect] == 3 || spell.effect_aura[effect] == 53 || spell.effect_aura[effect] == 89; // at each tick
}

// An aura that does nothing by itself, nor at its ticks.
bool does_nothing(gamedata::Spell const& spell, std::size_t effect) noexcept
{
    return spell.effect[effect] == 0 || spell.effect_aura[effect] == 4 || spell.effect_aura[effect] == 226;
}

struct Side
{
    double chance = 0;
    SpellHit hit = SpellHit::landed;
};
template <std::size_t N>
SpellHit one_roll(std::array<Side, N> const& sides, double roll) noexcept
{
    auto left = roll * 100;
    for (auto const& side : sides)
    {
        auto const chance = std::max(0.0, side.chance);
        if (left < chance)
            return side.hit;
        left -= chance;
    }
    return SpellHit::landed;
}

} // namespace

void to_schools(MagicTarget& target, std::uint8_t schools, std::array<std::int32_t, 7> const& resistances) noexcept
{
    constexpr unsigned physical = 1;
    constexpr unsigned holy = 2;
    target.physical = (schools & physical) != 0;
    target.holy = !target.physical && (schools & 0x7FU) == holy;
    target.resistance = 0;
    bool first = true;
    for (std::size_t i = 2; i < resistances.size() && !target.physical; ++i)
        if ((schools >> i & 1U) != 0)
        {
            target.resistance = first ? resistances[i] : std::min(target.resistance, resistances[i]);
            first = false;
        }
}

double magic_miss_chance(Expansion version, std::int32_t caster_level, float hit, MagicTarget const& target) noexcept
{
    auto const above = target.level - caster_level;
    double chance = base_miss + std::min(above, 2) + static_cast<double>(target.missed);
    if (above > 2)
        chance += (above - 2) * (target.of_a_player ? 7 : 11);
    return std::max(version < Expansion::wotlk ? 1.0 : 0.0, percent(chance - static_cast<double>(hit)));
}

double average_by_resistance(Expansion version, std::int32_t caster_level, std::int32_t penetration, MagicTarget const& target) noexcept
{
    if (target.holy || target.physical)
        return 0;
    auto const skill = std::max(caster_level * skill_a_level, 100);
    auto const resistance = target.resistance > 0 ? std::max(0, target.resistance - std::max(0, penetration)) : target.resistance;
    if (resistance < 0)
        return static_cast<double>(resistance) / skill;
    auto const average = version < Expansion::wotlk ? most_resisted * resistance / skill : resistance / (resistance + halving_resistance(caster_level));
    return std::min(average, most_resisted);
}

double average_resisted(Expansion version, std::int32_t caster_level, std::int32_t penetration, MagicTarget const& target) noexcept
{
    auto const average = average_by_resistance(version, caster_level, penetration, target);
    if (average < 0 || target.physical || target.of_a_player)
        return average;
    return std::min(average + (0.02 * std::max(0, target.level - caster_level)), most_resisted);
}

double resisted_share(Expansion version, double average, double roll) noexcept
{
    if (average <= 0)
        return average;
    auto const step = step_of(version);
    auto const steps = static_cast<int>(std::lround(1 / step));
    auto left = roll;
    for (int i = 0; i < steps; ++i)
    {
        auto const chance = likely(i * step, average, step);
        if (left < chance)
            return i * step;
        left -= chance;
    }
    return version < Expansion::wotlk ? 1 - step : 1;
}

Resistible resistible(Expansion version, gamedata::Spell const& spell, std::uint8_t effects) noexcept
{
    bool damage = false;
    bool more = false;
    bool any = false;
    for (std::size_t i = 0; i < spell.effect.size(); ++i)
    {
        if (spell.effect[i] == 0 || (effects >> i & 1U) == 0)
            continue;
        any = true;
        if (does_damage(spell, i))
            damage = true;
        else
            more = more || !does_nothing(spell, i);
    }
    if (!damage)
        return {.whole = any ? Whole::full : Whole::never};
    bool const old = version < Expansion::wotlk;
    bool const shared = (spell.attributes_ex_e & no_share_resisted) == 0;
    if (more)
        return {.whole = old ? Whole::full : Whole::half, .share = !old && shared};
    return {.whole = old && shared ? Whole::last_step : Whole::never, .share = shared};
}

bool always_hits(gamedata::Spell const& spell) noexcept
{
    return (spell.attributes_ex_c & hits_always) != 0;
}

double whole_resisted_chance(Expansion version, Whole whole, double average, bool caster_of_a_player) noexcept
{
    if (average <= 0)
        return 0;
    switch (whole)
    {
    case Whole::never: break;
    case Whole::last_step: return caster_of_a_player ? percent(likely(1, average, step_of(version)) * 100) : 0;
    case Whole::half: return percent(average * 50);
    case Whole::full: return percent(average * 100);
    }
    return 0;
}

double kind_resisted(gamedata::Spell const& spell, KindResistances const& resistances, std::uint8_t effects) noexcept
{
    auto const of = [](auto const& all, std::size_t kind) { return kind != 0 && kind < all.size() ? static_cast<double>(all[kind]) : 0.0; };
    double best = 0;
    for (std::size_t i = 0; i < spell.effect.size(); ++i)
        if (spell.effect[i] != 0 && (effects >> i & 1U) != 0)
            best = std::max(best, of(resistances.mechanic, spell.effect_mechanic[i]));
    return percent(of(resistances.dispel, spell.dispel_type) + of(resistances.mechanic, spell.mechanic) + best);
}

MagicChances magic_chances(Expansion version, gamedata::Spell const& spell, MagicCaster const& caster, MagicTarget const& target, std::uint8_t effects) noexcept
{
    MagicChances out;
    if (version >= Expansion::wotlk)
        out.deflected = static_cast<double>(target.deflected);
    if (always_hits(spell))
        return out;
    out.missed = magic_miss_chance(version, caster.level, caster.hit, target);
    auto const average = average_by_resistance(version, caster.level, caster.penetration, target);
    auto const whole = resistible(version, spell, effects).whole;
    out.resisted = percent(whole_resisted_chance(version, whole, average, caster.of_a_player) + static_cast<double>(target.kind_resisted));
    return out;
}

MagicOutcome magic_outcome(Expansion version, MagicChances const& chances, double roll) noexcept
{
    std::array const sides{Side{chances.missed, version < Expansion::wotlk ? SpellHit::resisted : SpellHit::missed}, Side{chances.resisted, SpellHit::resisted},
        Side{chances.deflected, SpellHit::deflected}};
    switch (one_roll(sides, roll))
    {
    case SpellHit::missed: return MagicOutcome::missed;
    case SpellHit::resisted: return MagicOutcome::resisted;
    case SpellHit::deflected: return MagicOutcome::deflected;
    default: return MagicOutcome::landed;
    }
}

SpellHit spell_hit(Expansion version, gamedata::Spell const& spell, SpellTarget const& target, MagicChances const& magic, Table const& weapon,
    SpellRolls const& rolls) noexcept
{
    if (target.dead)
        return SpellHit::landed;
    if (target.evades)
        return SpellHit::evaded;
    bool const immune = target.immune && (spell.attributes & no_immunity) == 0;
    if (target.helped)
        return immune ? SpellHit::immune : SpellHit::landed;
    if (rolls.reflected * 100 < static_cast<double>(target.reflected))
        return SpellHit::reflected;
    if (immune)
        return SpellHit::immune;
    if ((spell.attributes_ex_c & no_avoidance) != 0)
        return SpellHit::landed;
    if (spell.defense_type == by_magic)
        switch (magic_outcome(version, magic, rolls.hit))
        {
        case MagicOutcome::landed: return SpellHit::landed;
        case MagicOutcome::missed: return SpellHit::missed;
        case MagicOutcome::resisted: return SpellHit::resisted;
        case MagicOutcome::deflected: return SpellHit::deflected;
        }
    if (spell.defense_type != by_melee && spell.defense_type != by_range)
        return SpellHit::landed;
    bool const always = always_hits(spell);
    std::array const sides{Side{always ? 0 : weapon[Outcome::missed], SpellHit::missed},
        Side{always ? 0 : static_cast<double>(target.kind_resisted), SpellHit::resisted},
        Side{weapon[Outcome::dodged], SpellHit::dodged}, Side{weapon[Outcome::parried], SpellHit::parried},
        Side{version < Expansion::wotlk ? 0 : static_cast<double>(target.deflected), SpellHit::deflected}, Side{weapon[Outcome::blocked], SpellHit::blocked}};
    return one_roll(sides, rolls.hit);
}

double magic_critical_chance(bool caster_of_a_player, float critical, float taken) noexcept
{
    return caster_of_a_player && critical > 0 ? percent(static_cast<double>(critical) + static_cast<double>(taken)) : 0;
}

} // namespace cm::combat
