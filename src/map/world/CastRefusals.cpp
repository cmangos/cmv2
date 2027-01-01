// SPDX-License-Identifier: MIT
#include "map/world/Casts.h"

#include "game/spells/Attributes.h"
#include "game/spells/Enemies.h"
#include "map/world/Auras.h"
#include "map/world/Book.h"
#include "map/world/Death.h"
#include "map/world/Duels.h"
#include "map/world/Effects.h"
#include "map/world/Immunities.h"
#include "map/world/Recoveries.h"
#include "map/world/Situation.h"
#include "map/world/Talents.h"

namespace cm::map::world
{

using spells::CastResult;
using spells::Refusal;

Refusal refusal(MapCopy const& m, entt::entity who, gamedata::Spell const& spell, Situation& now, entt::entity on, std::optional<ByItem> const& item)
{
    now.request.now = time_of(m.now());
    if (item)
    {
        now.state.known = true;
        now.request.item = item->kind;
        now.request.item_recovery = item->recovery;
    }
    if (auto const refused = spells::check(magic(m)->spells, spell, now.caster, now.state, cooldowns_of(m, who), now.request))
        return refused;
    bool const on_unit = now.target && on != who;
    auto const reach = spells::reach_of(spell, on_unit);
    if (auto const why = immunity_refusal(m, who, on_unit ? on : who, spell, on_unit ? reach.target : reach.caster, on_unit && now.target->aimed.attackable);
        why != CastResult::none)
        return {why};
    if (!on_unit)
        for (auto const& one : magic(m)->companions.of(spell.id))
            if (one.when == spells::Companion::When::on_itself && has_aura(m, who, one.spell))
                return {CastResult::caster_aurastate};
    if (spells::has_effect(spell, spell_effect::teleport) && !has_a_home(m, who))
        return {CastResult::bad_targets};
    if (!now.request.place_distance && spells::aims_at_a_place(spell))
        return {CastResult::bad_targets};
    if (raises_the_dead(spell) && (!now.target || now.target->aimed.alive || !now.target->aimed.helpable))
        return {now.target && now.target->aimed.alive ? CastResult::target_not_dead : CastResult::bad_targets};
    if (item)
        if (auto const why = why_not_used(m, who, on_unit ? on : who, spell, *item); why != CastResult::none)
            return {why};
    if (spells::has_effect(spell, spell_effect::duel))
        if (auto const why = duel_refusal(m, who, on); why != CastResult::none)
            return {why};
    if (on_unit && !now.target->aimed.attackable)
        for (std::size_t i = 0; i < 3; ++i)
            if (spell.effect.at(i) == spell_effect::damage && (reach.target >> i & 1U) != 0)
                return {CastResult::bad_targets};
    if (auto const why = glyph_refusal(m, who, spell, item ? item->socket : 0))
        return why;
    for (std::size_t i = 0; i < 3; ++i)
        if (spell.effect.at(i) == spell_effect::set_of_talents && spells::amount(spell, i, now.caster).at(0) > sets_of_talents(m, who))
            return {CastResult::spell_unavailable};
    // On whom its client names, the checks looked at it. What is for who casts names nobody.
    if (!now.target && (spell.attributes_ex_d & spells::attribute_ex_d::never_bounces) == 0 && has_a_better(m, who, spell, m.ref(who).guid))
        return {CastResult::aura_bounced};
    return {};
}

} // namespace cm::map::world
