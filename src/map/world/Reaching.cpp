// SPDX-License-Identifier: MIT
#include "map/world/Reaching.h"

#include "game/spells/Targets.h"
#include "map/world/Allies.h"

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

} // namespace

Reaching all_reached(MapCopy& m, entt::entity who, entt::entity on, gamedata::Spell const& spell, spells::Caster const& how, bool hostile, bool triggered, client::SpellGo& go,
    std::optional<std::int32_t> amount)
{
    auto const reach = spells::reach_of(spell, on != entt::null);
    Reaching out{.others = {}, .own = reach.caster};
    auto const settle_for = [&](entt::entity one, std::uint8_t effects, bool strikes) {
        auto const& sent = out.others.emplace_back(one, settled(m, {.spell = spell, .caster = who, .on = one, .effects = effects, .how = how, .hostile = strikes, .amount = amount})).second;
        if (sent.missed)
        {
            go.misses.push_back({.target = m.ref(one).guid, .why = *sent.missed});
            go.head.flags |= client::cast_flag::misses;
        }
        else
            go.hits.push_back(m.ref(one).guid);
        return sent.missed.has_value();
    };
    auto allies = reach.allies != 0 ? allies_reached(m, who, on, spell, how, triggered) : std::vector<Reached>{};
    if (on != entt::null && reach.target != 0)
    {
        auto const its = std::ranges::find(allies, on, &Reached::who);
        out.missed = settle_for(on, static_cast<std::uint8_t>(reach.target | (its != allies.end() ? its->effects : 0)), hostile);
        std::erase_if(allies, [on](Reached const& one) { return one.who == on; });
    }
    if (out.missed && (spell.attributes_ex & all_or_none) != 0)
        out.own = 0;
    if (out.own != 0 && std::ranges::find(allies, who, &Reached::who) == allies.end()) // before the unit it is cast on, when they are the only two
        go.hits.insert(go.hits.begin(), m.ref(who).guid);
    for (auto const& one : allies)
        if (one.who == who)
        {
            out.own = static_cast<std::uint8_t>(out.own | one.effects);
            go.hits.push_back(m.ref(who).guid);
        }
        else
            settle_for(one.who, one.effects, false);
    return out;
}

void send_to_others(MapCopy& m, entt::entity who, gamedata::Spell const& spell, Reaching const& reaching)
{
    for (auto const& [one, sent] : reaching.others)
        send_later(m, who, one, m.now() + (sent.flies ? flight(m.place(who), m.place(one), spell.speed) : Clock::duration{}), sent, &land_spell);
}

} // namespace cm::map::world
