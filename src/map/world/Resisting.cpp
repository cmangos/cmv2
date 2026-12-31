// SPDX-License-Identifier: MIT
#include "map/world/Resisting.h"

#include "game/combat/Magic.h"
#include "game/spells/Attributes.h"
#include "map/world/AuraEffects.h"
#include "map/world/AuraRules.h"
#include "map/world/Effects.h"
#include "map/world/Shared.h"
#include "map/world/SpellDamage.h"
#include "map/world/Stats.h"
#include "map/world/WeaponBlows.h"

#include <algorithm>

namespace cm::map::world
{

using client::Miss;

namespace
{

struct Between // the two, as Magic.h asks for them
{
    combat::MagicCaster caster;
    combat::MagicTarget target;
};
Between between(MapCopy const& m, entt::entity caster, std::uint8_t level, entt::entity on, gamedata::Spell const& spell)
{
    Between out{.caster = {.level = level, .of_a_player = true}, .target = {.level = level_of(m, on), .of_a_player = true}};
    auto const schools = spells::schools_of(spell);
    if (auto const* const its = stats_of(m, on))
        combat::to_schools(out.target, schools, its->resistances);
    if (auto const* const by = caster == entt::null ? nullptr : stats_of(m, caster))
    {
        out.caster.hit = by->spell_hit;
        for (std::size_t school = 0; school < by->target_resistances.size(); ++school)
            if ((schools >> school & 1U) != 0)
                out.caster.penetration = std::max(out.caster.penetration, -by->target_resistances.at(school));
    }
    return out;
}

combat::KindResistances kinds_of(MapCopy const& m, entt::entity who)
{
    combat::KindResistances out;
    each_effect(m, who, aura_kind::resists_mechanic, [&](std::int64_t amount, std::uint32_t mechanic, auto const&...) {
        if (mechanic < out.mechanic.size())
            out.mechanic.at(mechanic) += static_cast<float>(amount);
    });
    each_effect(m, who, aura_kind::resists_dispel_type, [&](std::int64_t amount, std::uint32_t type, auto const&...) {
        if (type < out.dispel.size())
            out.dispel.at(type) += static_cast<float>(amount);
    });
    return out;
}

} // namespace

std::optional<Miss> missed_by(MapCopy& m, entt::entity caster, entt::entity on, gamedata::Spell const& spell, spells::Caster const& how, Target const& target)
{
    if (!target.immune && (!target.hostile || (spell.defense_type != of_magic && !strikes_with_a_weapon(spell))))
        return std::nullopt;
    auto const version = m.shared().version;
    auto two = between(m, caster, level_of(m, caster), on, spell);
    if (how.modifiers != nullptr)
        two.caster.hit = static_cast<float>(how.modifiers->apply(spell, spells::Op::resisted, static_cast<double>(two.caster.hit)));
    two.target.kind_resisted = static_cast<float>(combat::kind_resisted(spell, kinds_of(m, on)));
    auto const weapon = target.hostile && strikes_with_a_weapon(spell) ? chances_of(m, {.spell = spell, .by = caster, .on = on, .how = how}) : combat::Table{};
    // Nobody sends back nor deflects yet.
    auto const hit = combat::spell_hit(version, spell, {.helped = !target.hostile, .immune = target.immune, .kind_resisted = two.target.kind_resisted},
        combat::magic_chances(version, spell, two.caster, two.target), weapon, {.reflected = 0, .hit = target.immune ? 0.0 : static_cast<double>(roll(m))});
    if (hit == combat::SpellHit::landed)
        return std::nullopt;
    return static_cast<Miss>(hit); // the same numbers
}

double share_resisted(MapCopy& m, entt::entity caster, std::uint8_t caster_level, entt::entity on, gamedata::Spell const& spell)
{
    auto const version = m.shared().version;
    if (!combat::resistible(version, spell).share)
        return 0;
    auto const two = between(m, caster, caster_level, on, spell);
    auto const average = combat::average_resisted(version, caster_level, two.caster.penetration, two.target);
    return average == 0 ? 0 : combat::resisted_share(version, average, static_cast<double>(roll(m)));
}

std::uint32_t given_back(link::Expansion version, gamedata::Spell const& spell, spells::Caster const& how, std::uint32_t cost)
{
    if ((spell.attributes_ex & spells::attribute_ex::less_when_missed) != 0)
        return cost * 4 / 5;
    constexpr auto lost_when_missed = static_cast<spells::Op>(30); // a part, that a talent makes smaller
    if (version < link::Expansion::wotlk || (spell.attributes_ex & spells::attribute_ex::finishing_damage) == 0 || how.modifiers == nullptr)
        return 0;
    return cost - static_cast<std::uint32_t>(std::max(how.modifiers->apply(spell, lost_when_missed, static_cast<std::int32_t>(cost)), 0));
}

} // namespace cm::map::world
