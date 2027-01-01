// SPDX-License-Identifier: MIT
#include "map/world/Dispels.h"

#include "game/client/packets/Dispels.h"
#include "game/spells/Attributes.h"
#include "map/world/AuraEffects.h"
#include "map/world/AuraRules.h"
#include "map/world/Auras.h"
#include "map/world/Book.h"
#include "map/world/Effects.h"
#include "map/world/Fighting.h"
#include "map/world/Shared.h"
#include "map/world/Sight.h"
#include "map/world/SpellModifiers.h"

#include <algorithm>
#include <chrono>
#include <optional>
#include <utility>
#include <vector>

namespace cm::map::world
{

using client::Opcode;
using std::chrono::milliseconds;

namespace
{

constexpr std::uint32_t not_stolen = 0x00000040; // Spell::attributes_ex_d
constexpr std::uint8_t of_magic_type = 1;        // Spell::dispel_type
constexpr std::int32_t of_all_types = 7;         // magic, curses, diseases, poisons

bool has_mechanic(gamedata::Spell const& spell, std::int32_t mechanic)
{
    return mechanic != 0 && (spell.mechanic == mechanic || std::ranges::contains(spell.effect_mechanic, static_cast<std::uint8_t>(mechanic)));
}
bool is_of_type(gamedata::Spell const& spell, std::int32_t type)
{
    return spell.dispel_type != 0 && (type == of_all_types ? spell.dispel_type <= 4 : spell.dispel_type == type);
}

// `enemy`: it is cast on one that who casts may strike.
bool may_go(gamedata::Spell const& by, std::size_t effect, Aura const& aura, gamedata::Spell const& its, bool enemy)
{
    if (aura.origin != Aura::Origin::cast)
        return false;
    auto const what = by.effect_misc_value.at(effect);
    switch (by.effect.at(effect))
    {
    case spell_effect::dispel: return is_of_type(its, what) && (its.dispel_type != of_magic_type || aura.harmful != enemy);
    case spell_effect::dispel_mechanic: return has_mechanic(its, what);
    case spell_effect::steal: return is_of_type(its, what) && !aura.harmful && (its.attributes_ex_d & not_stolen) == 0;
    default: return false;
    }
}

struct Try
{
    std::uint32_t aura = 0; // its number
    std::uint8_t stacks = 1; // not tried yet
    std::uint8_t lost = 0;
};
std::vector<Try> all_that_may_go(MapCopy const& m, entt::entity by, entt::entity on, gamedata::Spell const& spell, std::size_t effect)
{
    std::vector<Try> out;
    auto const* const auras = m.registry().try_get<Auras>(on);
    if (auras == nullptr || (spell.effect.at(effect) == spell_effect::steal && by == on))
        return out;
    bool const enemy = by != on && may_strike(m, by, on);
    for (auto const& aura : auras->all)
        if (auto const* const its = spell_of(m, aura.spell); its != nullptr && may_go(spell, effect, aura, *its, enemy))
            out.push_back({.aura = aura.id, .stacks = std::max<std::uint8_t>(aura.stacks, 1)});
    return out;
}

Aura const* aura_of(MapCopy const& m, entt::entity who, std::uint32_t id)
{
    auto const& all = m.registry().get<Auras>(who).all;
    auto const at = std::ranges::find(all, id, &Aura::id);
    return at == all.end() ? nullptr : &*at;
}

// Percent.
double stays(MapCopy const& m, entt::entity by, entt::entity on, Aura const& aura)
{
    double chance = 0;
    auto const* const spell = spell_of(m, aura.spell);
    if (auto const caster = m.find(aura.caster); caster != entt::null && spell != nullptr)
        if (auto const* const modifiers = modifiers_of(m, caster))
            chance = modifiers->apply(*spell, spells::Op::dispelled, chance);
    if (by != on && may_strike(m, by, on))
        each_effect(m, on, aura_kind::resists_dispels, [&](std::int64_t amount, auto const&...) { chance += static_cast<double>(amount); });
    return chance;
}

// Those stacks go: the whole aura with the last.
void take(MapCopy& m, entt::entity who, std::uint32_t id, std::uint8_t stacks)
{
    auto& all = m.registry().get<Auras>(who).all;
    auto const at = std::ranges::find(all, id, &Aura::id);
    if (at == all.end())
        return;
    if (at->stacks > stacks)
        at->stacks = static_cast<std::uint8_t>(at->stacks - stacks);
    else
        remove_aura(m, who, id, Ending::dispelled);
}

void give(MapCopy& m, entt::entity thief, Aura const& stolen)
{
    auto const* const spell = spell_of(m, stolen.spell);
    if (spell == nullptr)
        return;
    auto const left = left_of(stolen, m.now());
    auto const longest = time_of(m, rules::Rule::cast_steal_time);
    put_aura(m, thief, {.spell = *spell, .caster = m.ref(thief).guid, .level = stolen.level, .effects = stolen.laid, .harmful = false,
        .amounts = stolen.amounts, .periods = stolen.periods, .lasts = left ? std::min(*left, longest) : longest});
}

// 1.12.1's Shield Slam takes one away every other time: its text says so, its row does not.
bool does_it(MapCopy& m, gamedata::Spell const& spell)
{
    constexpr std::uint8_t warriors = 4; // Spell::spell_class_set
    bool const slam = client::before(link::Expansion::tbc) && spell.spell_class_set == warriors && spells::has_effect(spell, spell_effect::damage);
    return !slam || roll(m) < 0.5F;
}

} // namespace

bool takes_auras_away(std::uint8_t effect) noexcept
{
    return effect == spell_effect::dispel || effect == spell_effect::dispel_mechanic || effect == spell_effect::steal;
}

void take_auras_away(MapCopy& m, entt::entity by, entt::entity on, gamedata::Spell const& spell, std::size_t effect, std::int32_t points)
{
    auto all = all_that_may_go(m, by, on, spell, effect);
    if (all.empty() || !does_it(m, spell))
        return;
    std::vector<std::uint32_t> failed;
    std::vector<std::size_t> went; // of `all`, in the order they did
    for (auto left = std::max(points, 1); left > 0; --left)
    {
        std::vector<std::size_t> open;
        for (std::size_t i = 0; i < all.size(); ++i)
            if (all.at(i).stacks != 0)
                open.push_back(i);
        if (open.empty())
            break;
        auto const at = open.at(std::min(static_cast<std::size_t>(static_cast<double>(roll(m)) * static_cast<double>(open.size())), open.size() - 1));
        auto& one = all.at(at);
        --one.stacks;
        auto const& aura = *aura_of(m, on, one.aura);
        if (auto const chance = stays(m, by, on, aura); chance > 0 && static_cast<double>(roll(m)) * 100 < chance)
        {
            failed.push_back(aura.spell);
            continue;
        }
        if (one.lost++ == 0)
            went.push_back(at);
    }

    client::Dispelled told{.target = m.ref(on).guid, .caster = m.ref(by).guid, .spell = spell.id};
    std::vector<Aura> stolen;
    for (auto const i : went)
    {
        auto const aura = *aura_of(m, on, all.at(i).aura);
        told.auras.push_back({.spell = aura.spell, .harmful = aura.harmful});
        if (spell.effect.at(effect) == spell_effect::steal)
            stolen.push_back(aura);
        take(m, on, aura.id, all.at(i).lost);
    }
    if (!went.empty())
    {
        settle(m, on);
        m.send(watchers(m, on, true), stolen.empty() ? Opcode::SMSG_SPELLDISPELLOG : Opcode::SMSG_SPELLSTEALLOG, client::write_dispelled(told));
    }
    if (!failed.empty())
        m.send(watchers(m, on, true), Opcode::SMSG_DISPEL_FAILED,
            client::write_not_dispelled({.caster = told.caster, .target = told.target, .spell = spell.id, .auras = std::move(failed)}));
    for (auto const& one : stolen)
        give(m, by, one);
    if (!stolen.empty())
        settle(m, by);
}

std::uint8_t would_take_away(MapCopy const& m, entt::entity by, entt::entity on, gamedata::Spell const& spell)
{
    std::uint8_t out = 0;
    for (std::size_t i = 0; i < 3; ++i)
        if (takes_auras_away(spell.effect.at(i)) && !all_that_may_go(m, by, on, spell, i).empty())
            out = static_cast<std::uint8_t>(out | 1U << i);
    return out;
}

} // namespace cm::map::world
