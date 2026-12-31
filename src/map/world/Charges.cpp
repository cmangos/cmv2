// SPDX-License-Identifier: MIT
#include "map/world/Charges.h"

#include "game/spells/Attributes.h"
#include "game/spells/Charges.h"
#include "map/world/AuraRules.h"
#include "map/world/Auras.h"
#include "map/world/Book.h"
#include "map/world/Procs.h"
#include "map/world/Shared.h"
#include "map/world/Situation.h"
#include "map/world/SpellModifiers.h"
#include "map/world/Stats.h"

#include <algorithm>
#include <chrono>

namespace cm::map::world
{

void spend_charges(MapCopy& m, entt::entity who, Cast const& cast, gamedata::Spell const& spell)
{
    auto const* const modifiers = modifiers_of(m, who);
    if (cast.triggered || modifiers == nullptr || !modifiers->counts_some())
        return;
    // What blows put back is not in it: both ends moved.
    auto const took = std::chrono::duration_cast<std::chrono::milliseconds>(cast.until - cast.since).count();
    auto const used = spells::used_up(magic(m)->spells, spell, caster_of(m, who, spell), powers_of(m, who),
        {.cast_ms = static_cast<std::uint32_t>(took), .paid = !cast.item && (spell.attributes_ex_f & spells::attribute_ex_f::takes_nothing) == 0});
    for (auto const id : used)
    {
        auto const& all = m.registry().get<Auras>(who).all;
        if (auto const at = std::ranges::find(all, id, &Aura::id); at != all.end() && at->spell != spell.id)
            spend_a_charge(m, who, id);
    }
}

std::string why_never_spent(gamedata::Spell const& spell, link::Expansion version, Tables const* tables)
{
    bool const modifies = spells::has_aura(spell, aura_kind::modifies) || spells::has_aura(spell, aura_kind::modifies_a_part);
    if (spell.proc_charges == 0 || (!modifies && !spells::has_aura(spell, aura_kind::damage_taken)))
        return {};
    if (spells::spent_by_casts(spell))
    {
        for (std::size_t i = 0; i < spell.effect_aura.size(); ++i)
            if ((spell.effect_aura.at(i) == aura_kind::modifies || spell.effect_aura.at(i) == aura_kind::modifies_a_part) &&
                spell.effect_misc_value.at(i) == static_cast<std::int32_t>(spells::Op::critical_damage))
                return "its charges are for critical strikes, that a script counts"; // Combustion, 3.3.5a
        return {};
    }
    auto const* const procs = tables == nullptr ? nullptr : tables->procs(version);
    if (!modifies && procs != nullptr && !procs->of(spell.id).empty())
        return {};
    return "nothing counts its charges yet";
}

std::uint8_t shown_count(MapCopy const& m, Aura const& aura, gamedata::Spell const& spell)
{
    if (spell.cumulative_aura > 1) // of those that say one, the official servers of 3.3.5a tell none
        return aura.stacks;
    auto const* const row = magic(m)->spells.client.find(spell.id);
    if (row == nullptr || row->proc_charges == 0)
        return 0;
    // One that spent its last is there until what it set off is done.
    return static_cast<std::uint8_t>(std::clamp<std::uint16_t>(aura.charges, 1, 255));
}

} // namespace cm::map::world
