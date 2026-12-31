// SPDX-License-Identifier: MIT
#include "map/world/OwnAuras.h"

#include "game/spells/Formulas.h"
#include "map/world/AuraDisplay.h"
#include "map/world/AuraRules.h"
#include "map/world/Book.h"
#include "map/world/Shared.h"
#include "map/world/SpellModifiers.h"
#include "map/world/Stats.h"

#include <algorithm>
#include <utility>

namespace cm::map::world
{

std::array<std::int32_t, 3> amounts_of(gamedata::Spell const& spell, std::uint8_t level, spells::Modifiers const* modifiers)
{
    std::array<std::int32_t, 3> out{};
    spells::Caster caster;
    caster.level = spells::spell_level(spell, level);
    caster.modifiers = modifiers;
    for (std::size_t i = 0; i < 3; ++i)
        out.at(i) = spells::amount(spell, i, caster).at(0);
    return out;
}

void add_own(MapCopy& m, entt::entity who, gamedata::Spell const& spell, Aura::Origin origin, WornSpell const& worn)
{
    auto effects = aura_effects(spell);
    for (std::size_t i = 0; i < 3; ++i)
        if (!acts_on_who_has_it(spell.effect.at(i)))
            effects = static_cast<std::uint8_t>(effects & ~(1U << i));
    if (effects == 0)
        return;
    auto const level = level_of(m, who);
    auto& auras = m.registry().get<Auras>(who);
    Aura aura;
    aura.id = ++auras.last_id;
    aura.spell = spell.id;
    aura.caster = m.ref(who).guid;
    aura.origin = origin;
    aura.effects = effects;
    aura.laid = effects;
    aura.level = level;
    aura.amounts = amounts_of(spell, level, modifiers_of(m, who));
    aura.source = worn.source;
    if (passive_is_shown(m.shared().version, spell))
        aura.slot = free_slot(auras, false);
    if (worn.amount != 0)
    {
        aura.fixed = true;
        aura.amounts.fill(worn.amount);
    }
    auras.all.push_back(aura);
}

void put_passive(MapCopy& m, entt::entity who, gamedata::Spell const& spell)
{
    if (!std::ranges::any_of(m.registry().get<Auras>(who).all, [&](Aura const& aura) { return aura.origin == Aura::Origin::passive && aura.spell == spell.id; }))
        add_own(m, who, spell, Aura::Origin::passive);
}

void forget_passive(MapCopy& m, entt::entity who, std::uint32_t spell)
{
    if (auto* const auras = m.registry().try_get<Auras>(who))
        std::erase_if(auras->all, [&](Aura const& aura) { return aura.origin == Aura::Origin::passive && aura.spell == spell; });
}

void wear_spells(MapCopy& m, entt::entity who, std::vector<WornSpell> spells)
{
    std::erase_if(m.registry().get<Auras>(who).all, [&](Aura const& aura) {
        if (aura.origin != Aura::Origin::worn)
            return false;
        auto const there = std::ranges::find_if(spells, [&](WornSpell const& one) {
            return one.source == aura.source && one.spell == aura.spell && (one.amount != 0) == aura.fixed &&
                   (one.amount == 0 || std::ranges::contains(aura.amounts, one.amount));
        });
        if (there == spells.end())
            return true;
        spells.erase(there);
        return false;
    });
    for (auto const& one : spells)
        if (auto const* const spell = spell_of(m, one.spell))
            add_own(m, who, *spell, Aura::Origin::worn, one);
}

bool level_passives(MapCopy& m, entt::entity who)
{
    bool other = false;
    auto const level = level_of(m, who);
    for (auto& aura : m.registry().get<Auras>(who).all)
        if (auto const* const spell = aura.origin != Aura::Origin::cast ? spell_of(m, aura.spell) : nullptr)
        {
            aura.level = level;
            if (!aura.fixed)
            {
                auto const before = std::exchange(aura.amounts, amounts_of(*spell, level, modifiers_of(m, who)));
                other = other || before != aura.amounts;
            }
        }
    return other;
}

} // namespace cm::map::world
