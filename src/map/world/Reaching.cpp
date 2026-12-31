// SPDX-License-Identifier: MIT
#include "map/world/Reaching.h"

#include "game/spells/Targets.h"
#include "map/world/Aboard.h"
#include "map/world/Book.h"
#include "map/world/Shared.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace cm::map::world
{

namespace
{

constexpr std::uint32_t all_or_none = 0x04000000; // Spell::attributes_ex: missed by one, it does nothing to anybody

// From centre to centre, however near: measured, the official servers had no least distance.
Clock::duration flight(Place const& from, Place const& to, float speed)
{
    auto const yards = std::hypot(from.x - to.x, from.y - to.y, from.z - to.z);
    return std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>{static_cast<double>(yards) / static_cast<double>(speed)});
}

// What it lays on the ground, and where: told with the cast, with those who are there already when its row is for them.
void look_at_the_ground(MapCopy const& m, Leaves const& it, client::SpellGo& go, Reaching& out)
{
    auto const& spell = it.spell;
    for (std::size_t i = 0; i < spell.effect.size(); ++i)
    {
        auto const under = spells::ground_of(spell, i);
        auto const over = spells::enemies_of(spell, i);
        if (under == spells::Around::nobody && over != spells::Around::channel)
            continue;
        auto const at = middle_of(m, it, under == spells::Around::nobody ? over : under);
        if (!at)
            continue;
        go.targets.mask |= client::target_flag::to_place;
        go.targets.to = {.transport = 0, .x = at->x, .y = at->y, .z = at->z};
        if (under == spells::Around::nobody)
            continue;
        out.where = *at;
        out.ground = static_cast<std::uint8_t>(out.ground | 1U << i);
        if (spells::ground_names_them(spell, i))
            for (auto const who : enemies_within(m, it.caster, *at, spells::radius(magic(m)->spells, spell, i, it.how), looks(spell, it.triggered)))
                if (auto const guid = m.ref(who).guid; go.hits.size() < most_reached && !std::ranges::contains(go.hits, guid) &&
                                                       !std::ranges::contains(go.misses, guid, &client::SpellMiss::target))
                    go.hits.push_back(guid);
    }
}

} // namespace

std::optional<Place> aimed_at(MapCopy const& m, client::SpellTargets const& targets)
{
    if ((targets.mask & client::target_flag::to_place) == 0)
        return std::nullopt;
    Place const at{targets.to.x, targets.to.y, targets.to.z, 0};
    return targets.to.transport == 0 ? std::optional{at} : in_the_world(m, targets.to.transport, at);
}

Reaching all_reached(MapCopy& m, Leaves const& it, bool hostile, client::SpellGo& go)
{
    auto const who = it.caster;
    auto const on = it.on;
    auto const& spell = it.spell;
    auto const reach = spells::reach_of(spell, on != entt::null);
    Reaching out{.others = {}, .own = static_cast<std::uint8_t>(reach.caster | reach.here)};
    auto const settle_for = [&](entt::entity one, std::uint8_t effects, bool strikes, double left = 1) {
        auto const& sent =
            out.others.emplace_back(one, settled(m, {.spell = spell, .caster = who, .on = one, .effects = effects, .how = it.how, .hostile = strikes, .amount = it.amount, .left = left})).second;
        if (sent.missed)
        {
            go.misses.push_back({.target = m.ref(one).guid, .why = *sent.missed});
            go.head.flags |= client::cast_flag::misses;
        }
        else
            go.hits.push_back(m.ref(one).guid);
        return sent.missed.has_value();
    };
    auto allies = reach.allies != 0 ? allies_reached(m, who, on, spell, it.how, it.triggered) : std::vector<Reached>{};
    auto enemies = reach.enemies != 0 ? enemies_reached(m, it) : std::vector<Reached>{};
    auto const around = enemies; // with the unit it is cast on, when it is one of them
    if (on != entt::null && reach.target != 0)
    {
        auto effects = reach.target;
        for (auto* const all : {&allies, &enemies})
            if (auto const its = std::ranges::find(*all, on, &Reached::who); its != all->end())
            {
                effects = static_cast<std::uint8_t>(effects | its->effects);
                all->erase(its);
            }
        out.missed = settle_for(on, effects, hostile);
    }
    if (out.missed && (spell.attributes_ex & all_or_none) != 0)
        out.own = 0;
    if (reach.caster != 0 && out.own != 0 && std::ranges::find(allies, who, &Reached::who) == allies.end()) // before the unit it is cast on, when they are the only two
        go.hits.insert(go.hits.begin(), m.ref(who).guid);
    auto const jumps = reach.jumps != 0 ? jumps_of(m, it) : Jumps{};
    for (auto const& jump : jumps.all)
        if (jump.to == who) // a healing that comes back to who cast it
        {
            out.own = static_cast<std::uint8_t>(out.own | jumps.effects);
            out.own_left = jump.left;
            go.hits.push_back(m.ref(who).guid);
        }
        else
            settle_for(jump.to, jumps.effects, !jumps.heals, jump.left);
    for (auto const& one : allies)
        if (one.who == who)
        {
            out.own = static_cast<std::uint8_t>(out.own | one.effects);
            go.hits.push_back(m.ref(who).guid);
        }
        else
            settle_for(one.who, one.effects, false);
    for (auto const& one : enemies)
        settle_for(one.who, one.effects, true);
    // To more of them than a spell harms wholly, less to each.
    auto const is_around = [&](auto const& one) { return !one.second.missed && std::ranges::contains(around, one.first, &Reached::who); };
    if (auto const part = spells::part_for_each(m.shared().version, static_cast<std::size_t>(std::ranges::count_if(out.others, is_around)), m.shared().game.of(rules::Rule::cast_area_targets));
        part < 1)
        for (auto& one : out.others)
            if (is_around(one))
                one.second.damage *= part;
    look_at_the_ground(m, it, go, out);
    return out;
}

void send_to_others(MapCopy& m, entt::entity who, gamedata::Spell const& spell, Reaching const& reaching)
{
    for (auto const& [one, sent] : reaching.others)
        send_later(m, who, one, m.now() + (sent.flies ? flight(m.place(who), m.place(one), spell.speed) : Clock::duration{}), sent, &land_spell);
}

} // namespace cm::map::world
