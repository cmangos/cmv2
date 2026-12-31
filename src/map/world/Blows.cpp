// SPDX-License-Identifier: MIT
#include "map/world/Blows.h"

#include "game/client/packets/Combat.h"
#include "game/client/packets/MoveOrders.h"
#include "game/spells/Attributes.h"
#include "map/world/Auras.h"
#include "map/world/Book.h"
#include "map/world/Casts.h"
#include "map/world/Controls.h"
#include "map/world/Death.h"
#include "map/world/Duels.h"
#include "map/world/Emotes.h"
#include "map/world/Fighting.h"
#include "map/world/Happenings.h"
#include "map/world/Shared.h"
#include "map/world/Sight.h"

#include <algorithm>
#include <vector>

namespace cm::map::world
{

using client::Field;
using client::Opcode;

namespace
{

constexpr int deepest = 4; // a blow set off just before another, itself just before another...

struct Nested // of the map: the blows that are being struck
{
    int depth = 0;
};

bool may_land(MapCopy const& m, Blow const& blow)
{
    if (blow.on == entt::null || !m.registry().all_of<Player>(blow.on) || life_of(m, blow.on) != Life::alive)
        return false;
    return blow.by == entt::null || blow.by == blow.on || may_strike(m, blow.by, blow.on);
}

std::uint64_t guid_of(MapCopy const& m, entt::entity who)
{
    return who == entt::null ? 0 : m.ref(who).guid;
}

// Its auras that end with what it takes. Those that only bore so much of it are not in that log: the official servers never named one there.
void break_auras(MapCopy& m, Blow const& blow)
{
    auto const by = spells::aura_interrupt::damage | (blow.hit.direct() ? spells::aura_interrupt::direct_damage : 0U);
    std::vector<std::uint32_t> ids;
    client::BrokenAuras broken{.target = m.ref(blow.on).guid, .caster = guid_of(m, blow.by), .spell = blow.hit.spell, .auras = {}};
    for (auto const& aura : m.registry().get<Auras>(blow.on).all)
        if (auto const* const spell = aura.origin == Aura::Origin::cast && (blow.hit.spell == 0 || aura.spell != blow.hit.spell) ? spell_of(m, aura.spell) : nullptr;
            spell != nullptr && (spell->aura_interrupt_flags & by) != 0)
        {
            ids.push_back(aura.id);
            broken.auras.push_back({.spell = aura.spell, .harmful = aura.harmful});
        }
    auto const worn = worn_through(m, blow.on, blow.hit.damage, blow.hit.spell);
    if (!ids.empty() || !worn.empty())
    {
        if (client::since(link::Expansion::wotlk) && !ids.empty()) // 2.4.3's client would read it, the official servers never sent it one
            m.send(watchers(m, blow.on, true), Opcode::SMSG_SPELLBREAKLOG, client::write_broken_auras(broken));
        ids.insert(ids.end(), worn.begin(), worn.end());
        for (auto const id : ids)
            remove_aura(m, blow.on, id, Ending::broken);
        settle(m, blow.on);
    }
    auto const* const cast = m.registry().try_get<Cast>(blow.on);
    auto const* const spell = cast != nullptr && cast->channels ? spell_of(m, cast->spell) : nullptr;
    if (spell != nullptr && (spell->channel_interrupt_flags & by) != 0)
        stop_casting(m, blow.on, spells::CastResult::interrupted);
}

void get_up(MapCopy& m, entt::entity who)
{
    if (stand_state(m, who) == 0)
        return;
    stand(m, who, 0);
    m.send(who, Opcode::SMSG_STANDSTATE_UPDATE, client::write_stand_state_update(0));
}

void disturb_its_cast(MapCopy& m, Blow const& blow)
{
    auto const* const cast = m.registry().try_get<Cast>(blow.on);
    auto const* const spell = cast == nullptr ? nullptr : spell_of(m, cast->spell);
    if (cast != nullptr && (spell == nullptr || (cast->channels && blow.by == blow.on)))
        return;
    if (auto const* const by = blow.hit.spell == 0 ? nullptr : spell_of(m, blow.hit.spell);
        by != nullptr && ((by->attributes_ex_c & spells::attribute_ex_c::as_a_tick) != 0 || (by->attributes_ex_g & spells::attribute_ex_g::disturbs_no_cast) != 0))
        return;
    if (cast == nullptr)
        push_back(m, blow.on); // what it shoots, if it does
    else if (!cast->channels && (spell->interrupt_flags & spells::interrupt::damage) != 0)
        stop_casting(m, blow.on, spells::CastResult::interrupted_combat);
    else if (cast->channels || (spell->attributes_ex_f & spells::attribute_ex_f::never_put_back) == 0)
        push_back(m, blow.on);
}

void tell(MapCopy& m, Blow const& blow, Taken const& taken, Journal const& journal)
{
    auto const& hit = blow.hit;
    if (journal)
        return journal(m, taken);
    if (!taken.landed || hit.spell == 0 || (hit.kind != Hit::Kind::magic && hit.kind != Hit::Kind::ability))
        return;
    m.send(watchers(m, blow.on, true), Opcode::SMSG_SPELLNONMELEEDAMAGELOG,
        client::write_spell_damage({.target = m.ref(blow.on).guid, .caster = guid_of(m, blow.by), .spell = hit.spell, .damage = hit.damage, .overkill = taken.too_much,
            .schools = hit.schools, .absorbed = hit.absorbed, .resisted = hit.resisted, .blocked = hit.blocked,
            .flags = hit.critical ? client::spell_damage_flag::critical : 0U}));
}

void say_so(MapCopy& m, Blow const& blow, Taken const& taken)
{
    if (is_heard<Struck>(m))
        happened(m, Struck{.by = blow.by == entt::null ? EntityRef{} : m.ref(blow.by), .on = m.ref(blow.on), .hit = blow.hit, .taken = taken});
}

void set_health(MapCopy& m, entt::entity who, std::uint32_t health)
{
    m.set(who, Field::UNIT_FIELD_HEALTH, health, m.by(who));
}

} // namespace

Taken strike(MapCopy& m, Blow const& blow, Journal const& journal)
{
    if (!may_land(m, blow))
        return {};
    auto const& hit = blow.hit;
    bool const by_another = blow.by != entt::null && blow.by != blow.on;
    if (by_another && hit.direct())
        fight(m, blow.by, blow.on);

    auto& nested = m.registry().ctx().emplace<Nested>();
    if (auto const& before = m.shared().subjects.striking(); !before.empty() && nested.depth < deepest)
    {
        ++nested.depth;
        for (auto const hook : before)
            hook(m, blow);
        --nested.depth;
        if (!may_land(m, blow)) // one of them was enough
            return {};
    }

    Taken taken;
    if (hit.missed)
    {
        tell(m, blow, taken, journal);
        say_so(m, blow, taken);
        return taken;
    }
    taken.landed = true;
    if (hit.kind != Hit::Kind::world && (hit.damage != 0 || hit.absorbed != 0))
        break_auras(m, blow);
    if (hit.direct() && by_another)
        get_up(m, blow.on);

    // What it loses is known now: without one of its auras it may have had less.
    auto const had = m.get(blow.on, Field::UNIT_FIELD_HEALTH);
    taken.lost_the_duel = by_another && hit.damage != 0 && hit.damage >= had - 1 && are_fighting(m, blow.on, blow.by);
    taken.died = !taken.lost_the_duel && hit.damage >= had;
    taken.lost = std::min(hit.damage, taken.lost_the_duel ? had - 1 : had);
    taken.too_much = hit.damage - taken.lost;
    if (taken.lost_the_duel)
        lose_the_duel(m, blow.on, [&] { tell(m, blow, taken, journal); });
    else
        tell(m, blow, taken, journal);
    say_so(m, blow, taken);
    if (taken.died)
    {
        die(m, blow.on, {.by = blow.by == entt::null ? EntityRef{} : m.ref(blow.by), .spell = hit.spell});
        return taken;
    }
    set_health(m, blow.on, had - taken.lost);
    if (hit.direct() && taken.lost != 0)
        disturb_its_cast(m, blow);
    return taken;
}

void spend_health(MapCopy& m, entt::entity who, std::uint32_t amount)
{
    if (life_of(m, who) != Life::alive)
        return;
    auto const had = m.get(who, Field::UNIT_FIELD_HEALTH);
    set_health(m, who, had - std::min(amount, had - 1));
}

} // namespace cm::map::world
