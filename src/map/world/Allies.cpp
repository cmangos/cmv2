// SPDX-License-Identifier: MIT
#include "map/world/Allies.h"

#include "game/spells/Allies.h"
#include "game/spells/Attributes.h"
#include "map/world/Book.h"
#include "map/world/Death.h"
#include "map/world/Fighting.h"
#include "map/world/Groups.h"
#include "map/world/Shared.h"
#include "map/world/Spells.h"

#include <algorithm>
#include <array>
#include <span>

namespace cm::map::world
{

namespace
{

spells::Ally ally(MapCopy const& m, GroupMember const& one)
{
    auto const& at = m.place(one.entity);
    auto const most = m.get(one.entity, client::Field::UNIT_FIELD_MAXHEALTH);
    return {.x = at.x, .y = at.y, .z = at.z, .subgroup = one.subgroup, .class_id = m.registry().get<Character>(one.entity).identity.class_id,
        .level = m.get(one.entity, client::Field::UNIT_FIELD_LEVEL), .alive = life_of(m, one.entity) == Life::alive,
        .health = most == 0 ? 0.0 : static_cast<double>(m.get(one.entity, client::Field::UNIT_FIELD_HEALTH)) / most};
}

} // namespace

bool may_help(MapCopy const& m, entt::entity who, entt::entity whom)
{
    auto const& r = m.registry();
    return who == whom || (r.get<Player>(who).side == r.get<Player>(whom).side && !may_strike(m, who, whom));
}

std::vector<Reached> allies_reached(MapCopy const& m, entt::entity caster, entt::entity on, gamedata::Spell const& spell, spells::Caster const& how, bool triggered)
{
    std::vector<Reached> out;
    bool const looks = triggered ? (spell.attributes_ex_e & spells::attribute_ex_e::always_in_sight) != 0 : (spell.attributes_ex_b & spells::attribute_ex_b::through_walls) == 0;
    for (std::size_t i = 0; i < spell.effect.size(); ++i)
    {
        auto const rule = spells::ally_rule(spell, i);
        if (!rule)
            continue;
        auto const centre = rule.around == spells::AllyRule::Around::caster || on == entt::null ? caster : on;
        auto const alone = std::array{GroupMember{.guid = m.ref(centre).guid, .entity = centre, .subgroup = 0}};
        auto const group = group_here(m, centre);
        auto const all = group.empty() ? std::span<GroupMember const>{alone} : group;
        auto const middle = ally(m, *std::ranges::find(all, centre, &GroupMember::entity));
        auto const radius = spells::radius(magic(m)->spells, spell, i, how);
        std::vector<entt::entity> reached;
        std::vector<spells::Ally> theirs;
        for (auto const& one : all)
        {
            auto const its = ally(m, one);
            // Seen from who casts, wherever the middle is.
            if (!spells::reaches(spell, rule, middle, its, radius) || !may_help(m, caster, one.entity) ||
                (looks && one.entity != caster && !in_line_of_sight(m, m.place(caster), m.place(one.entity))))
                continue;
            reached.push_back(one.entity);
            theirs.push_back(its);
        }
        auto const add = [&](entt::entity who) {
            auto at = std::ranges::find(out, who, &Reached::who);
            if (at == out.end())
                at = out.insert(at, {.who = who});
            at->effects = static_cast<std::uint8_t>(at->effects | 1U << i);
        };
        if (rule.most_wounded)
            for (auto const place : spells::most_wounded(theirs, spell.max_targets))
                add(reached.at(place));
        else
            std::ranges::for_each(reached, add);
    }
    std::ranges::sort(out, {}, [&](Reached const& one) { return m.ref(one.who).guid; });
    return out;
}

} // namespace cm::map::world
