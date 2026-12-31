// SPDX-License-Identifier: MIT
#include "game/spells/Allies.h"

#include "game/spells/Checks.h"

#include <algorithm>
#include <numeric>

namespace cm::spells
{

AllyRule ally_rule(gamedata::Spell const& spell, std::size_t effect) noexcept
{
    using Around = AllyRule::Around;
    using Of = AllyRule::Of;
    switch (spell.effect.at(effect))
    {
    case 0:
    case 18: // the dead
    case 113:
    case 27: // on the ground, or kept around someone
    case 35:
    case 65:
    case 119:
    case 128:
    case 129:
    case 143: return {};
    default: break;
    }
    if (spell.effect_chain_targets.at(effect) > 1)
        return {};
    auto const a = spell.implicit_target_a.at(effect);
    auto const b = spell.implicit_target_b.at(effect);
    auto const is = [&](std::uint8_t first, std::uint8_t second) { return a == first && b == second; };
    constexpr std::uint8_t caster = 1;
    constexpr std::uint8_t friendly = 21;
    constexpr std::uint8_t where_it_stands = 22;
    constexpr std::uint8_t beside_the_target = 63;
    constexpr std::uint8_t where_the_target_is = 87;
    if (is(20, 0) || is(where_it_stands, 33))
        return {Around::caster, Of::subgroup};
    if (is(56, 0) || is(caster, 56))
        return {Around::caster, Of::raid};
    if (is(37, 0) || is(friendly, 37))
        return {Around::target, Of::subgroup};
    if (is(61, 0))
        return {Around::target, Of::class_in_raid};
    // "Friends", says the row; those of the raid, the official servers. How many is in no row for most of them.
    if (spell.max_targets != 0 && is(where_it_stands, 30))
        return {Around::caster, Of::raid, true};
    if (spell.max_targets != 0 && (is(beside_the_target, 31) || is(where_the_target_is, 31)))
        return {Around::target, Of::raid, true};
    return {};
}

bool reaches(gamedata::Spell const& spell, AllyRule const& rule, Ally const& centre, Ally const& one, float radius) noexcept
{
    if (!rule || !one.alive || too_high_for(spell, one.level) || (rule.of == AllyRule::Of::subgroup && one.subgroup != centre.subgroup) ||
        (rule.of == AllyRule::Of::class_in_raid && one.class_id != centre.class_id))
        return false;
    auto const x = one.x - centre.x;
    auto const y = one.y - centre.y;
    auto const z = one.z - centre.z;
    return (x * x) + (y * y) + (z * z) <= radius * radius;
}

std::vector<std::size_t> most_wounded(std::vector<Ally> const& all, std::size_t most)
{
    std::vector<std::size_t> out(all.size());
    std::iota(out.begin(), out.end(), std::size_t{0});
    std::ranges::stable_sort(out, {}, [&](std::size_t i) { return all[i].health; });
    out.resize(std::min(out.size(), most));
    std::ranges::sort(out);
    return out;
}

} // namespace cm::spells
