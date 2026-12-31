// SPDX-License-Identifier: MIT
// The effects of one kind that act on someone now, for what is asked at each blow.
#pragma once

#include "game/spells/Attributes.h"
#include "map/world/Auras.h"
#include "map/world/Book.h"

#include <cstdint>

namespace cm::map::world
{

// f(amount, misc, spell, aura, effect); the amount is that of all its stacks. f may not change the auras.
template <class F>
void each_effect(MapCopy const& m, entt::entity who, std::uint16_t kind, F const& f)
{
    auto const* const auras = m.registry().try_get<Auras>(who);
    if (auras == nullptr)
        return;
    for (auto const& aura : auras->all)
    {
        auto const* const spell = spell_of(m, aura.spell);
        if (spell == nullptr || !spells::has_aura(*spell, kind) || !acts(m, who, aura, *spell))
            continue;
        for (std::size_t i = 0; i < aura.amounts.size(); ++i)
            if ((aura.effects >> i & 1U) != 0 && spell->effect_aura.at(i) == kind)
                f(std::int64_t{aura.amounts.at(i)} * aura.stacks, static_cast<std::uint32_t>(spell->effect_misc_value.at(i)), *spell, aura, i);
    }
}

} // namespace cm::map::world
