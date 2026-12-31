// SPDX-License-Identifier: MIT
#include "map/world/AreaAuras.h"

#include "game/spells/Formulas.h"
#include "map/world/Allies.h"
#include "map/world/AuraRules.h"
#include "map/world/Auras.h"
#include "map/world/Book.h"
#include "map/world/Casts.h"
#include "map/world/Death.h"
#include "map/world/Effects.h"
#include "map/world/Groups.h"
#include "map/world/Shared.h"
#include "map/world/Subjects.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <vector>

namespace cm::map::world
{

using std::chrono::milliseconds;

namespace
{

constexpr milliseconds lender_beat{4800};
constexpr milliseconds holder_beat{4700};

struct Lender
{
    std::uint64_t deadline = 0;   // its beat; 0: it lends nothing
    std::vector<EntityRef> to;    // who has something of it; some may have it no more
};
struct Borrower
{
    std::uint64_t deadline = 0;
};

bool for_the_raid(gamedata::Spell const& spell, std::uint8_t effects)
{
    return std::ranges::any_of(std::array{0U, 1U, 2U}, [&](std::size_t i) { return (effects >> i & 1U) != 0 && spell.effect.at(i) == spell_effect::raid_aura; });
}

std::uint8_t lent_effects(gamedata::Spell const& spell, std::uint8_t effects)
{
    for (std::size_t i = 0; i < 3; ++i)
        if (!is_lent(spell.effect.at(i)))
            effects = static_cast<std::uint8_t>(effects & ~(1U << i));
    return effects;
}

bool is_there(MapCopy const& m, entt::entity who, std::uint32_t spell, std::uint64_t caster)
{
    return std::ranges::any_of(m.registry().get<Auras>(who).all,
        [&](Aura const& aura) { return aura.origin == Aura::Origin::cast && aura.spell == spell && aura.caster == caster; });
}

// It may have this aura of that one, wherever they stand.
bool may_borrow(MapCopy const& m, entt::entity from, entt::entity to, gamedata::Spell const& spell, std::uint8_t effects)
{
    return life_of(m, from) == Life::alive && life_of(m, to) == Life::alive && (for_the_raid(spell, effects) ? same_group(m, from, to) : same_subgroup(m, from, to)) && may_help(m, from, to);
}

float reach_of(MapCopy const& m, entt::entity from, gamedata::Spell const& spell, std::uint8_t effects)
{
    auto const how = caster_of(m, from, spell);
    float out = 0;
    for (std::size_t i = 0; i < 3; ++i)
        if ((effects >> i & 1U) != 0)
            out = std::max(out, spells::radius(magic(m)->spells, spell, i, how));
    return out;
}

// All that was lent to this one, and for which f(the aura, its spell) says so, goes.
template <class F>
void take_back(MapCopy& m, entt::entity who, F const& f)
{
    std::vector<std::uint32_t> out;
    auto const own = m.ref(who).guid;
    for (auto const& aura : m.registry().get<Auras>(who).all)
        if (auto const* const spell = aura.origin == Aura::Origin::cast && aura.caster != own ? spell_of(m, aura.spell) : nullptr;
            spell != nullptr && lent_effects(*spell, aura.laid) != 0 && f(aura, *spell))
            out.push_back(aura.id);
    for (auto const id : out)
        remove_aura(m, who, id);
    if (!out.empty())
        settle(m, who);
}

void borrower_looks(MapCopy& m, entt::entity who, Deadline const& deadline)
{
    if (auto const* const its = m.registry().try_get<Borrower>(who); its == nullptr || its->deadline != deadline.number)
        return;
    bool some = false;
    take_back(m, who, [&](Aura const& aura, gamedata::Spell const& spell) {
        auto const from = m.find(aura.caster);
        bool const keeps = from != entt::null && may_borrow(m, from, who, spell, aura.laid) && within(m.place(from), m.place(who), reach_of(m, from, spell, aura.laid));
        some = some || keeps;
        return !keeps;
    });
    m.registry().get<Borrower>(who).deadline = some ? m.later(m.now() + holder_beat, who, &borrower_looks) : 0;
}

// False: it lends nothing.
bool lend(MapCopy& m, entt::entity from)
{
    if (life_of(m, from) != Life::alive)
        return false;
    auto const ref = m.ref(from);
    std::vector<Aura> mine;
    for (auto const& aura : m.registry().get<Auras>(from).all)
        if (auto const* const spell = aura.origin == Aura::Origin::cast && aura.caster == ref.guid ? spell_of(m, aura.spell) : nullptr;
            spell != nullptr && lent_effects(*spell, aura.laid) != 0)
            mine.push_back(aura);
    auto const members = std::vector(group_here(m, from).begin(), group_here(m, from).end());
    for (auto const& aura : mine)
    {
        auto const& spell = *spell_of(m, aura.spell);
        auto const effects = lent_effects(spell, aura.laid);
        auto const reach = reach_of(m, from, spell, effects);
        for (auto const& one : members)
        {
            auto const to = one.entity;
            if (to == from || !within(m.place(to), m.place(from), reach) || !may_borrow(m, from, to, spell, effects) || is_there(m, to, aura.spell, ref.guid))
                continue;
            if (put_aura(m, to, {.spell = spell, .caster = ref.guid, .level = aura.level, .effects = effects, .harmful = false, .amounts = aura.amounts, .periods = aura.periods,
                                    .lasts = left_of(aura, m.now())}) == 0)
                continue; // a better one is there
            settle(m, to);
            if (auto& all = m.registry().get<Lender>(from).to; !std::ranges::contains(all, m.ref(to)))
                all.push_back(m.ref(to));
            if (auto& its = m.registry().get_or_emplace<Borrower>(to); its.deadline == 0)
                its.deadline = m.later(m.now() + holder_beat, to, &borrower_looks);
        }
    }
    return !mine.empty();
}

void lender_beats(MapCopy& m, entt::entity who, Deadline const& deadline)
{
    if (auto const* const its = m.registry().try_get<Lender>(who); its == nullptr || its->deadline != deadline.number)
        return;
    bool const some = lend(m, who);
    m.registry().get<Lender>(who).deadline = some ? m.later(m.now() + lender_beat, who, &lender_beats) : 0;
}

// From now on; its beat goes on if it has one.
void begins(MapCopy& m, entt::entity who)
{
    if (!m.registry().all_of<Lender>(who))
        m.registry().emplace<Lender>(who);
    if (lend(m, who) && m.registry().get<Lender>(who).deadline == 0)
        m.registry().get<Lender>(who).deadline = m.later(m.now() + lender_beat, who, &lender_beats);
}

// `spell` 0: all that it lends.
void ends(MapCopy& m, entt::entity who, std::uint32_t spell)
{
    auto const* const its = m.registry().try_get<Lender>(who);
    if (its == nullptr)
        return;
    auto const guid = m.ref(who).guid;
    for (auto const& ref : std::vector{its->to})
        if (auto const to = m.find(ref); to != entt::null)
            take_back(m, to, [&](Aura const& aura, auto const&) { return aura.caster == guid && (spell == 0 || aura.spell == spell); });
}

void on_put(MapCopy& m, AuraPut const& it)
{
    auto const who = it.caster == it.on.guid ? m.find(it.on) : entt::null;
    if (auto const* const spell = who == entt::null ? nullptr : spell_of(m, it.spell); spell != nullptr && lent_effects(*spell, 7) != 0)
        begins(m, who);
}

void on_gone(MapCopy& m, AuraGone const& it)
{
    if (auto const who = it.caster == it.on.guid ? m.find(it.on) : entt::null; who != entt::null && !has_aura(m, who, it.spell))
        ends(m, who, it.spell);
}

void leaves(MapCopy& m, entt::entity who)
{
    ends(m, who, 0);
    take_back(m, who, [](auto const&...) { return true; });
}

// Neither what was lent to it, nor what it stands in (Ground.h), is of its own: nothing would take it away when its player comes back.
void saves(MapCopy const& m, entt::entity who, Character& to)
{
    auto& rows = to.rows;
    auto const own = m.ref(who).guid;
    for (auto const& aura : m.registry().get<Auras>(who).all)
    {
        auto const* const spell = aura.origin == Aura::Origin::cast ? spell_of(m, aura.spell) : nullptr;
        if (spell == nullptr || std::ranges::none_of(std::array{0U, 1U, 2U}, [&](std::size_t i) {
                return (aura.laid >> i & 1U) != 0 && (spell->effect.at(i) == spell_effect::ground || (aura.caster != own && is_lent(spell->effect.at(i))));
            }))
            continue;
        auto const row = std::ranges::find_if(rows.character_aura, [&](auto const& one) { return static_cast<std::uint32_t>(one.spell_id) == aura.spell && one.caster_guid == aura.caster; });
        if (row == rows.character_aura.end())
            continue;
        std::erase_if(rows.character_aura_effect, [index = row->aura_index](auto const& effect) { return effect.aura_index == index; });
        rows.character_aura.erase(row);
    }
}

} // namespace

void group_changed(MapCopy& m, entt::entity who)
{
    auto const* const auras = m.registry().try_get<Auras>(who);
    if (auras == nullptr || magic(m) == nullptr)
        return;
    auto const no_more = [&](entt::entity to) {
        take_back(m, to, [&](Aura const& aura, gamedata::Spell const& spell) {
            auto const from = m.find(aura.caster);
            return from == entt::null || !may_borrow(m, from, to, spell, aura.laid);
        });
    };
    no_more(who);
    if (auto const* const its = m.registry().try_get<Lender>(who))
        for (auto const& ref : std::vector{its->to})
            if (auto const to = m.find(ref); to != entt::null)
                no_more(to);
}

void area_auras(Subjects& to)
{
    to.hears<AuraPut>(&on_put);
    to.hears<AuraGone>(&on_gone);
    to.hears<Died>([](MapCopy& m, Died const& it) {
        if (auto const who = m.find(it.who); who != entt::null && m.registry().all_of<Player>(who))
            leaves(m, who);
    });
    to.hears<LivesAgain>([](MapCopy& m, LivesAgain const& it) {
        if (auto const who = m.find(it.who); who != entt::null)
            begins(m, who);
    });
    to.arrived([](MapCopy& m, entt::entity who) {
        if (magic(m) != nullptr)
            begins(m, who); // with what it was kept, or came with
    });
    to.leaves(&leaves);
    to.departs(&leaves);
    to.saves(&saves); // after auras
}

} // namespace cm::map::world
