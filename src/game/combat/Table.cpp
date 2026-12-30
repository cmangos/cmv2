// SPDX-License-Identifier: MIT
#include "game/combat/Table.h"

#include <algorithm>

namespace cm::combat
{

namespace
{

constexpr double base_miss = 5;
constexpr double second_weapon_miss = 19;
constexpr double between_players = 0.04; // a point of skill
constexpr double on_a_creature = 0.1;
constexpr std::int32_t two_levels = 10; // in points
constexpr std::int32_t skill_a_level = 5;

double percent(double value) noexcept
{
    return std::clamp(value, 0.0, 100.0);
}

std::int32_t gap(Striker const& striker, Target const& target) noexcept
{
    return target.defense - striker.skill;
}

// What `points` of a rating are worth, never more than `most`: as for dodge and parry (stats).
double diminished(double points, double most, double k) noexcept
{
    return most > 0 && points > 0 ? points * most / (points + (most * k)) : points;
}

double miss_chance(Expansion version, Blow blow, Striker const& striker, Target const& target) noexcept
{
    auto const points = gap(striker, target);
    double chance = base_miss + static_cast<double>(target.missed);
    double hit = static_cast<double>(striker.hit);
    if (blow == Blow::weapon && striker.two_weapons)
        chance += second_weapon_miss;
    if (target.of_a_player)
    {
        auto const rated = version >= Expansion::wotlk ? std::clamp(points, 0, target.rated_defense) : 0;
        chance += (points - rated) * between_players +
                  diminished(rated * between_players, static_cast<double>(target.missed_most), static_cast<double>(target.diminishing));
    }
    else if (points <= two_levels)
        chance += points * on_a_creature;
    else
    {
        chance += points * 2 * on_a_creature;
        if (version < Expansion::wotlk)
            hit = std::max(0.0, hit - ((points - two_levels) * 2 * on_a_creature));
    }
    return percent(chance - hit);
}

// To dodge, to parry: 0 stays 0, it cannot.
double avoided(double own, double more, Striker const& striker) noexcept
{
    return own > 0 ? percent(own + more - (striker.expertise * 0.25)) : 0;
}

double dodge_chance(Striker const& striker, Target const& target) noexcept
{
    if (target.player && target.behind)
        return 0;
    return avoided(static_cast<double>(target.dodge), gap(striker, target) * (target.of_a_player ? between_players : on_a_creature), striker);
}

double parry_chance(Striker const& striker, Target const& target) noexcept
{
    if (target.behind)
        return 0;
    auto const points = gap(striker, target);
    double a_point = between_players;
    if (!target.of_a_player)
        a_point = points > two_levels ? 0.6 : on_a_creature;
    return avoided(static_cast<double>(target.parry), points * a_point, striker);
}

double glancing_chance(Expansion version, Striker const& striker, Target const& target) noexcept
{
    if (!striker.of_a_player || target.of_a_player)
        return 0;
    // What the skill has above 5 a level changes nothing.
    auto const points = target.defense - std::min(striker.skill, striker.level * skill_a_level);
    if (version < Expansion::tbc)
        return percent((striker.spell_caster ? std::min(striker.level, 30) : 10) + (points * 2));
    constexpr std::int32_t four_levels = 20;
    return percent(points < four_levels ? 6 + (points * 1.2) : 10 + (points * 2.0));
}

double crushing_chance(Expansion version, Striker const& striker, Target const& target) noexcept
{
    if (striker.of_a_player)
        return 0;
    // Nor what the defense has above 5 a level.
    auto const points = striker.skill - std::min(target.defense, target.level * skill_a_level);
    return points >= (version < Expansion::wotlk ? 15 : 20) ? percent((points * 2) - 15) : 0;
}

} // namespace

Outcome Table::at(double roll) const noexcept
{
    auto left = roll * 100;
    for (std::size_t i = 0; i < chances.size(); ++i)
    {
        if (left < chances[i])
            return static_cast<Outcome>(i);
        left -= chances[i];
    }
    return Outcome::plain;
}

double Table::share(Outcome outcome) const noexcept
{
    double left = 100;
    for (std::size_t i = 0; i < chances.size(); ++i)
    {
        auto const taken = std::min(left, chances[i]);
        if (static_cast<std::size_t>(outcome) == i)
            return taken;
        left -= taken;
    }
    return left;
}

std::uint8_t Table::looked_at(Outcome outcome) const noexcept
{
    std::uint8_t bits = 0;
    auto const look = [&](Outcome at, std::uint8_t bit) {
        if (outcome >= at && (*this)[at] > 0)
            bits = static_cast<std::uint8_t>(bits | bit);
    };
    look(Outcome::dodged, 1);
    look(Outcome::parried, 2);
    look(Outcome::blocked, 4);
    return bits;
}

double critical_chance(Striker const& striker, Target const& target) noexcept
{
    if (target.player && target.seated)
        return 100;
    double chance = static_cast<double>(striker.critical);
    if (!(chance > 0))
        return 0;
    if (target.of_a_player)
        chance -= gap(striker, target) * between_players;
    else
    {
        // Neither does the skill of the weapon count here, but the level.
        auto const points = target.defense - (striker.level * skill_a_level);
        chance -= points * (points > 0 ? 2 * on_a_creature : between_players);
    }
    return percent(chance + static_cast<double>(target.critical_taken));
}

double block_chance(Striker const& striker, Target const& target) noexcept
{
    auto const own = static_cast<double>(target.block);
    if (!(own > 0) || target.behind || target.helpless || (target.player && target.seated))
        return 0;
    auto const points = gap(striker, target);
    return percent(own + (target.of_a_player ? points * between_players : std::min(points, 0) * on_a_creature));
}

Table table(Expansion version, Blow blow, Striker const& striker, Target const& target) noexcept
{
    Table out;
    auto const set = [&out](Outcome outcome, double chance) { out.chances[static_cast<std::size_t>(outcome)] = chance; };
    set(Outcome::missed, miss_chance(version, blow, striker, target));
    if (blow != Blow::ranged && !target.helpless && !(target.player && target.seated))
    {
        set(Outcome::dodged, dodge_chance(striker, target));
        set(Outcome::parried, parry_chance(striker, target));
    }
    if (blow != Blow::weapon)
        return out;
    set(Outcome::glancing, glancing_chance(version, striker, target));
    set(Outcome::blocked, block_chance(striker, target));
    set(Outcome::critical, critical_chance(striker, target));
    set(Outcome::crushing, crushing_chance(version, striker, target));
    return out;
}

} // namespace cm::combat
