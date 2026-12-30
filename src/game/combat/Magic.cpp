// SPDX-License-Identifier: MIT
#include "game/combat/Magic.h"

#include <algorithm>
#include <cmath>

namespace cm::combat
{

namespace
{

constexpr double base_miss = 4;
constexpr double most_resisted = 0.75;
constexpr std::int32_t skill_a_level = 5;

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
    case 121: return true;
    default: break;
    }
    return spell.effect_aura[effect] == 3 || spell.effect_aura[effect] == 53 || spell.effect_aura[effect] == 89; // at each tick
}

} // namespace

double magic_miss_chance(Expansion version, std::int32_t caster_level, float hit, MagicTarget const& target) noexcept
{
    auto const above = target.level - caster_level;
    double chance = base_miss + std::min(above, 2) + static_cast<double>(target.missed);
    if (above > 2)
        chance += (above - 2) * (target.of_a_player ? 7 : 11);
    return std::max(version < Expansion::wotlk ? 1.0 : 0.0, percent(chance - static_cast<double>(hit)));
}

double average_resisted(Expansion version, std::int32_t caster_level, std::int32_t penetration, MagicTarget const& target) noexcept
{
    double average = 0;
    auto const skill = std::max(caster_level * skill_a_level, 100);
    if (!target.holy)
    {
        auto const resistance = target.resistance > 0 ? std::max(0, target.resistance - std::max(0, penetration)) : target.resistance;
        if (resistance < 0)
            return static_cast<double>(resistance) / skill;
        average = version < Expansion::wotlk ? most_resisted * resistance / skill : resistance / (resistance + halving_resistance(caster_level));
    }
    if (!target.of_a_player)
        average += 0.02 * std::max(0, target.level - caster_level);
    return std::min(average, most_resisted);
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

bool all_or_nothing(Expansion version, gamedata::Spell const& spell) noexcept
{
    constexpr std::uint8_t scripted = 3;
    constexpr std::uint8_t casts_another = 64;
    bool damage = false;
    bool direct = false;
    bool more = false;
    for (std::size_t i = 0; i < spell.effect.size(); ++i)
    {
        auto const effect = spell.effect[i];
        if (effect == 0 || effect == scripted || effect == casts_another)
            continue;
        if (does_damage(spell, i))
        {
            damage = true;
            direct = direct || spell.effect_aura[i] == 0;
        }
        else
            more = true;
    }
    if (!damage)
        return more;
    if (version >= Expansion::wotlk)
        return !direct;
    return more || !direct; // one that only does damage at each tick lands or not; each tick then has its own share
}

double whole_resisted_chance(Expansion version, double average, bool all_or_nothing) noexcept
{
    if (average <= 0)
        return 0;
    if (all_or_nothing)
        return percent(average * 100);
    return version < Expansion::wotlk ? percent(likely(1, average, step_of(version)) * 100) : 0;
}

MagicOutcome magic_outcome(Expansion version, MagicChances const& chances, double roll) noexcept
{
    auto const at = roll * 100;
    if (at < chances.missed)
        return version < Expansion::wotlk ? MagicOutcome::resisted : MagicOutcome::missed;
    return at < chances.missed + chances.resisted ? MagicOutcome::resisted : MagicOutcome::landed;
}

double magic_critical_chance(bool caster_of_a_player, float critical, float taken) noexcept
{
    return caster_of_a_player && critical > 0 ? percent(static_cast<double>(critical) + static_cast<double>(taken)) : 0;
}

} // namespace cm::combat
