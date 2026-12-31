// SPDX-License-Identifier: MIT
#include "map/world/AuraWeighing.h"

#include "game/spells/Formulas.h"
#include "game/spells/Stacking.h"
#include "game/spells/Targets.h"
#include "map/world/Book.h"
#include "map/world/Casts.h"
#include "map/world/Effects.h"
#include "map/world/Shared.h"

#include <cmath>

namespace cm::map::world
{

namespace
{

using spells::Laid;
using spells::Weighing;

struct Scales // kept from one time to the next: they ask for no more memory
{
    Weighing weighing;
    std::vector<Laid> there;
};
Scales& scales()
{
    static thread_local Scales its;
    return its;
}

spells::Stacking const* stacking_of(MapCopy const& m)
{
    return m.shared().tables->stacking(m.shared().version);
}

Laid laid(spells::Stacking const& stacking, Aura const& aura)
{
    Laid out{.is = stacking.find(aura.spell), .caster = aura.caster, .amounts = aura.amounts, .slot = aura.slot == Aura::no_slot ? Laid::no_slot : std::uint16_t{aura.slot}};
    for (std::size_t i = 0; i < out.amounts.size(); ++i)
        if ((aura.laid >> i & 1U) == 0)
            out.amounts.at(i) = 0; // kept away by an immunity
    return out;
}

// In the order they came.
std::vector<Laid> const& all_laid(MapCopy const& m, entt::entity who, spells::Stacking const& stacking)
{
    auto& out = scales().there;
    out.clear();
    for (auto const& aura : m.registry().get<Auras>(who).all)
    {
        out.push_back(laid(stacking, aura));
        if (aura.origin == Aura::Origin::cast)
            continue;
        // Its own: what it knows or wears takes nobody's place, and leaves by other ways.
        auto const* const spell = spell_of(m, aura.spell);
        auto& is = out.back().is;
        if (spell == nullptr || is == nullptr || (is->flags & spells::Kinship::passive) == 0 || !acts(m, who, aura, *spell))
            is = nullptr;
    }
    return out;
}

bool one_at_a_time(Laid const& there, spells::Kinship const& comes, std::uint64_t caster)
{
    return (there.is->one_on_target & comes.one_on_target) != 0 || (there.caster == caster && (there.is->one_of_caster & comes.one_of_caster) != 0);
}

} // namespace

Welcome welcome_of(MapCopy const& m, entt::entity who, Aura const& comes)
{
    Welcome out{.acting = comes.laid};
    auto const* const stacking = stacking_of(m);
    if (stacking == nullptr)
        return out;
    auto const& there = all_laid(m, who, *stacking);
    auto& weighing = scales().weighing;
    auto const its = laid(*stacking, comes);
    if (weighing.put(*stacking, there, its) == Weighing::Coming::refused)
        return {.refused = true};
    auto const& all = m.registry().get<Auras>(who).all;
    out.acting = static_cast<std::uint8_t>(comes.laid & weighing.acting_of_the_coming());
    if (auto const at = weighing.instead_of(); at != Weighing::none)
        out.instead_of = all.at(at).id;
    for (std::size_t i = 0; i < all.size(); ++i)
        if (weighing.leaves(i))
            (one_at_a_time(there.at(i), *its.is, comes.caster) ? out.family : out.beaten).push_back(all.at(i).id);
    return out;
}

bool weigh_again(MapCopy& m, entt::entity who)
{
    auto const* const stacking = stacking_of(m);
    if (stacking == nullptr)
        return false;
    auto const& there = all_laid(m, who, *stacking);
    auto& weighing = scales().weighing;
    weighing.look(*stacking, there);
    bool other = false;
    auto& all = m.registry().get<Auras>(who).all;
    for (std::size_t i = 0; i < all.size(); ++i)
    {
        auto const now = static_cast<std::uint8_t>(all.at(i).laid & weighing.acting(i));
        other = other || now != all.at(i).effects;
        all.at(i).effects = now;
    }
    return other;
}

bool has_a_better(MapCopy const& m, entt::entity who, gamedata::Spell const& spell, std::uint64_t caster)
{
    auto const by = m.find(caster);
    if (by == entt::null || !m.registry().all_of<Auras>(who))
        return false;
    auto const reach = spells::reach_of(spell, who != by);
    Aura comes;
    comes.spell = spell.id;
    comes.caster = caster;
    comes.laid = who != by ? reach.target : reach.caster;
    auto const how = caster_of(m, by, spell);
    for (std::size_t i = 0; i < 3; ++i)
    {
        if ((comes.laid >> i & 1U) == 0)
            continue;
        if (spell.effect.at(i) != spell_effect::aura)
            return false;
        constexpr float most = 0.999F; // it is refused only if its best is not enough
        comes.amounts.at(i) = static_cast<std::int32_t>(std::lround(aura_amount(m, by, spell, i, how, spells::amount(spell, i, how).at(most))));
    }
    return comes.laid != 0 && welcome_of(m, who, comes).refused;
}

} // namespace cm::map::world
