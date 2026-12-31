// SPDX-License-Identifier: MIT
#include "game/combat/Damage.h"

#include <algorithm>
#include <cmath>

namespace cm::combat
{

namespace
{

constexpr std::int32_t skill_a_level = 5;
constexpr std::int32_t last_plain_level = 59; // since 2.4.3 a level above counts for 5.5
constexpr double most_armor_share = 0.75;

double counted_level(Expansion version, std::int32_t level) noexcept
{
    return version >= Expansion::tbc && level > last_plain_level ? level + (4.5 * (level - last_plain_level)) : level;
}

std::uint32_t whole(double value) noexcept
{
    constexpr double noise = 1e-6; // 800 x 1.13 x 1.5 is 1,356, not 1,355.9999999
    return value > 0 ? static_cast<std::uint32_t>(std::min(value + noise, 4294967295.0)) : 0;
}
std::int32_t nearest(double value) noexcept
{
    return static_cast<std::int32_t>(std::lround(std::clamp(value, -2147483647.0, 2147483647.0)));
}

// Armour lets one point through, always.
double through_armor(Expansion version, double damage, double armor, std::int32_t level) noexcept
{
    return damage > 0 ? std::max(1.0, damage * (1 - armor_share(version, armor, level))) : 0;
}

// What is absorbed off each part, and the totals.
void settle(Damage& damage, Defenses const& defenses) noexcept
{
    auto mana = defenses.mana;
    std::uint64_t total = 0;
    for (auto& part : damage.parts)
    {
        auto const taken = absorb(defenses.shields, part.schools, part.damage, mana);
        part.absorbed = taken.damage;
        mana -= taken.mana;
        damage.mana += taken.mana;
        total += part.damage - taken.damage;
    }
    damage.total = static_cast<std::uint32_t>(std::min<std::uint64_t>(total, 0xFFFFFFFF));
    damage.overkill = damage.total > defenses.health ? damage.total - defenses.health : 0;
}

} // namespace

double armor_share(Expansion version, double armor, std::int32_t striker_level) noexcept
{
    if (!(armor > 0))
        return 0;
    auto const against = (85 * counted_level(version, striker_level)) + 400;
    return std::min(armor / (armor + against), most_armor_share);
}

double armor_left(double armor, double ignored, double percent, std::int32_t target_level) noexcept
{
    auto const left = std::max(0.0, armor - ignored);
    auto const reached = std::min(left, (left + 400 + (85 * counted_level(Expansion::wotlk, target_level))) / 3);
    return left - (reached * std::clamp(percent, 0.0, 100.0) / 100);
}

std::int32_t glancing_points(Expansion version, Striker const& striker, Target const& target) noexcept
{
    auto const skill = version < Expansion::tbc ? striker.skill : std::min(striker.skill, striker.level * skill_a_level);
    return target.defense - skill;
}

Between glancing_kept(Expansion version, std::int32_t points, bool spell_caster) noexcept
{
    if (points < 0)
        return {};
    bool const old_caster = version < Expansion::tbc && spell_caster;
    // Since 2.4.3 a strike on one three levels above, or more, keeps a tenth more than the slope says: 65 to 85 %, and not 55 to 75.
    double const more = version >= Expansion::tbc && points > 10 ? 0.1 : 0;
    double const most = std::clamp((old_caster ? 0.9 : 1.2) + more - (0.03 * points), 0.2, 0.99);
    double const least = std::clamp((old_caster ? 0.6 : 1.3) + more - (0.05 * points), 0.01, std::min(old_caster ? 0.6 : 0.91, most));
    return {least, most};
}

double normal_seconds(std::uint32_t kind) noexcept
{
    // axes, maces, polearms, swords, staves, spears, fishing poles: in two hands
    constexpr std::uint32_t two_hands = 1U << 1U | 1U << 5U | 1U << 6U | 1U << 8U | 1U << 10U | 1U << 17U | 1U << 20U;
    constexpr std::uint32_t shoots = 1U << 2U | 1U << 3U | 1U << 16U | 1U << 18U; // and what is thrown
    constexpr std::uint32_t dagger = 1U << 15U;
    if ((kind & two_hands) != 0)
        return 3.3;
    if ((kind & shoots) != 0)
        return 2.8;
    return (kind & dagger) != 0 ? 1.7 : 2.4;
}

double critical_factor(bool spell_of_magic, float more, float talents) noexcept
{
    auto const factor = (spell_of_magic ? 1.5 : 2.0) * (1 + (static_cast<double>(more) / 100));
    return std::max(1.0, 1 + ((factor - 1) * (1 + (static_cast<double>(talents) / 100))));
}

Resilience resilience(Expansion version, float percent) noexcept
{
    Resilience out;
    if (version < Expansion::tbc || !(percent > 0))
        return out;
    auto const p = static_cast<double>(percent);
    bool const newer = version >= Expansion::wotlk;
    out.critical_chance = p;
    out.critical_factor = 1 - (newer ? std::min(p * 2.2, 33.0) : std::min(p * 2, 25.0)) / 100;
    if (newer)
        out.factor = 1 - (std::min(p * 2, 100.0) / 100);
    else
        out.tick_factor = 1 - (std::min(p, 100.0) / 100);
    return out;
}

Absorbed absorb(std::span<Shield> shields, std::uint8_t schools, std::uint32_t damage, std::uint32_t mana) noexcept
{
    Absorbed out;
    auto const take = [&](bool costly) {
        for (auto& shield : shields)
        {
            auto const left = damage - out.damage;
            if (left == 0)
                return;
            if ((shield.mana > 0) != costly || (shield.schools & schools) == 0 || shield.left <= 0)
                continue;
            auto taken = std::min(left, static_cast<std::uint32_t>(shield.left));
            if (costly)
            {
                auto const each = static_cast<double>(shield.mana);
                taken = std::min(taken, whole((mana - out.mana) / each));
                out.mana += std::min(mana - out.mana, whole(taken * each));
            }
            shield.left -= static_cast<std::int32_t>(taken);
            out.damage += taken;
        }
    };
    take(false);
    take(true);
    return out;
}

Damage strike_damage(Expansion version, Outcome outcome, std::span<const Part> parts, Striker const& striker, Target const& target,
    Defenses const& defenses, double critical, StrikeRolls const& rolls)
{
    double factor = defenses.taken;
    if (striker.of_a_player)
        factor *= defenses.resilience.factor;
    double struck = 1; // by the table
    switch (outcome)
    {
    case Outcome::critical: struck = critical * defenses.resilience.critical_factor; break;
    case Outcome::crushing: struck = 1.5; break;
    case Outcome::glancing: {
        auto const kept = glancing_kept(version, glancing_points(version, striker, target), striker.spell_caster);
        struck = kept.least + ((kept.most - kept.least) * std::clamp(rolls.glancing, 0.0, 1.0));
        break;
    }
    default: break;
    }
    // Dodged, parried or missed: only what it would have been, for the rage.
    bool const lands = outcome > Outcome::parried;
    std::uint32_t shield = outcome == Outcome::blocked ? defenses.block_value : 0;
    Damage out;
    for (auto const& part : parts)
    {
        auto const through = (part.schools & physical) != 0 ? through_armor(version, part.damage, defenses.armor, striker.level) : part.damage;
        auto left = whole(through * factor * struck);
        if (lands)
            out.raw += part.damage * factor * struck;
        auto& told = out.parts.emplace_back();
        told.schools = part.schools;
        auto const resisted = (part.schools & physical) != 0 ? 0 : nearest(left * part.resisted);
        out.for_rage += static_cast<double>(left) - resisted;
        if (!lands)
            continue;
        auto const stopped = std::min(shield, left);
        shield -= stopped;
        out.blocked += stopped;
        left -= stopped;
        told.resisted = (part.schools & physical) != 0 ? 0 : nearest(left * part.resisted);
        told.damage = static_cast<std::uint32_t>(static_cast<std::int64_t>(left) - told.resisted);
    }
    if (outcome == Outcome::missed)
        out.for_rage = 0;
    settle(out, defenses);
    return out;
}

Damage spell_damage(Expansion version, SpellBlow const& blow, Defenses const& defenses)
{
    Damage out;
    out.raw = blow.amount;
    auto& told = out.parts.emplace_back();
    told.schools = blow.schools;
    double left = blow.amount;
    if ((blow.schools & physical) != 0)
    {
        if (!blow.tick)
            left = through_armor(version, left, defenses.armor, blow.caster_level);
    }
    else
    {
        told.resisted = nearest(left * blow.resisted);
        left -= told.resisted;
    }
    left *= defenses.taken * blow.critical;
    if (blow.critical > 1)
        left *= defenses.resilience.critical_factor;
    if (blow.tick)
        left *= defenses.resilience.tick_factor;
    if (blow.by_a_player)
        left *= defenses.resilience.factor;
    told.damage = whole(left);
    out.for_rage = told.damage;
    if (blow.blocked)
    {
        out.blocked = std::min(defenses.block_value, told.damage);
        told.damage -= out.blocked;
    }
    settle(out, defenses);
    return out;
}

std::optional<double> power_share(Expansion version, gamedata::Spell const& spell, std::size_t effect) noexcept
{
    constexpr std::uint8_t of_magic = 1;
    if (version < Expansion::wotlk || effect >= spell.effect_bonus_coefficient.size())
        return std::nullopt;
    auto const share = static_cast<double>(spell.effect_bonus_coefficient[effect]);
    // A hammer or a judgement goes by the weapon's rules and has its share all the same.
    if (spell.defense_type != of_magic && (spell.school_mask <= physical || share == 1))
        return std::nullopt;
    return share;
}

double usual_power_share(std::uint32_t cast_ms, bool area) noexcept
{
    return std::clamp(cast_ms, 1500U, 7000U) / 3500.0 * (area ? 0.5 : 1.0);
}

double usual_tick_share(std::uint32_t duration_ms, std::uint32_t period_ms) noexcept
{
    if (period_ms == 0 || duration_ms < period_ms)
        return 0;
    auto const ticks = duration_ms / period_ms;
    return duration_ms / 15000.0 / ticks;
}

double low_rank_kept(Expansion version, gamedata::Spell const& spell, std::int32_t caster_level, bool in_its_row) noexcept
{
    if (spell.spell_level == 0)
        return 1;
    double kept = 1;
    if (spell.spell_level < 20 && !in_its_row)
        kept -= (20 - spell.spell_level) * 0.0375;
    if (version >= Expansion::tbc && spell.max_level > spell.spell_level)
    {
        auto const most = static_cast<double>(spell.max_level);
        kept *= version < Expansion::wotlk ? std::min(1.0, (most + 6) / std::max(1, caster_level)) : std::clamp((22 + most - caster_level) / 20, 0.0, 1.0);
    }
    return std::max(0.0, kept);
}

} // namespace cm::combat
