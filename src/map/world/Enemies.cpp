// SPDX-License-Identifier: MIT
#include "map/world/Enemies.h"

#include "game/client/packets/Movement.h"
#include "game/spells/Attributes.h"
#include "map/world/Auras.h"
#include "map/world/Book.h"
#include "map/world/Death.h"
#include "map/world/Fighting.h"
#include "map/world/Ground.h"
#include "map/world/Groups.h"
#include "map/world/Moves.h"
#include "map/world/Shared.h"
#include "map/world/Spells.h"

#include <algorithm>
#include <bit>
#include <tuple>

namespace cm::map::world
{

using client::Field;
using rules::Rule;
using spells::Around;

namespace
{

float apart(Place const& a, Place const& b) // squared
{
    auto const x = a.x - b.x;
    auto const y = a.y - b.y;
    auto const z = a.z - b.z;
    return (x * x) + (y * y) + (z * z);
}

// How far its body goes, that a spell needs only touch. Nothing for a player (measured).
float size_of(MapCopy const& m, entt::entity who)
{
    return m.registry().all_of<Player>(who) ? 0.0F : std::bit_cast<float>(m.get(who, Field::UNIT_FIELD_COMBATREACH));
}

bool runs(MapCopy const& m, entt::entity who)
{
    namespace f = client::move_flag;
    auto const* const motion = m.registry().try_get<Motion>(who);
    auto const flags = motion == nullptr ? 0U : motion->last.flags;
    return (flags & (f::forward | f::backward | f::strafe_left | f::strafe_right)) != 0 && (flags & f::walk) == 0;
}

// Without the walls.
std::vector<entt::entity> those_near(MapCopy const& m, entt::entity by, Place const& at, float radius)
{
    constexpr float widest = 10; // of the creatures: looked at a little farther than the spell goes
    std::vector<entt::entity> out;
    m.around(at, radius + widest, [&](Link const& one) {
        auto const who = one.entity;
        if (who == by || !m.registry().all_of<Auras>(who)) // no unit
            return;
        auto const reach = radius + size_of(m, who);
        if (apart(m.place(who), at) <= reach * reach && may_strike(m, by, who) && life_of(m, who) == Life::alive)
            out.push_back(who);
    });
    return out;
}

std::int64_t lacks(MapCopy const& m, entt::entity who)
{
    return std::int64_t{m.get(who, Field::UNIT_FIELD_MAXHEALTH)} - std::int64_t{m.get(who, Field::UNIT_FIELD_HEALTH)};
}

// Whom a healing may jump to: those of the raid of who casts when the first is one of them, else any friend.
std::vector<entt::entity> friends_near(MapCopy const& m, entt::entity by, entt::entity first, Place const& at, float yards)
{
    std::vector<entt::entity> out;
    auto const add = [&](entt::entity who) {
        if (within(m.place(who), at, yards) && life_of(m, who) == Life::alive && may_help(m, by, who))
            out.push_back(who);
    };
    if (same_group(m, by, first))
        for (auto const& one : group_here(m, by))
            add(one.entity);
    else
        m.around(at, yards, [&](Link const& one) {
            if (m.registry().all_of<Player>(one.entity))
                add(one.entity);
        });
    return out;
}

} // namespace

bool looks(gamedata::Spell const& spell, bool triggered) noexcept
{
    return triggered ? (spell.attributes_ex_e & spells::attribute_ex_e::always_in_sight) != 0 : (spell.attributes_ex_b & spells::attribute_ex_b::through_walls) == 0;
}

std::vector<entt::entity> enemies_within(MapCopy const& m, entt::entity by, Place const& at, float radius, bool seen)
{
    auto out = those_near(m, by, at, radius);
    if (seen)
        std::erase_if(out, [&](entt::entity who) { return !in_line_of_sight(m, at, m.place(who)); });
    std::ranges::sort(out, {}, [&](entt::entity who) { return m.ref(who).guid; });
    return out;
}

std::optional<Place> middle_of(MapCopy const& m, Leaves const& it, Around around)
{
    switch (around)
    {
    case Around::nobody: return std::nullopt;
    case Around::caster:
    case Around::front: return m.place(it.caster);
    case Around::target: return m.place(it.on == entt::null ? it.caster : it.on);
    case Around::place: return it.place;
    case Around::channel: return ground_of_channel(m, it.caster);
    }
    return std::nullopt;
}

std::vector<Reached> enemies_reached(MapCopy const& m, Leaves const& it)
{
    auto const& spell = it.spell;
    std::vector<Reached> out;
    struct Looked
    {
        Around around = Around::nobody;
        float radius = 0;
        std::vector<entt::entity> all;
    } last; // most of these spells do several things to the same ones
    for (std::size_t i = 0; i < spell.effect.size(); ++i)
    {
        auto const around = spells::enemies_of(spell, i);
        auto const middle = middle_of(m, it, around);
        if (!middle)
            continue;
        auto radius = spells::radius(magic(m)->spells, spell, i, it.how);
        if ((around == Around::caster || around == Around::front) && runs(m, it.caster))
            radius += yards_of(m, Rule::cast_moving_distance);
        if (around != last.around || radius != last.radius)
        {
            auto all = those_near(m, it.caster, *middle, radius);
            if (around == Around::front)
                std::erase_if(all, [&, angle = m.shared().game.of(Rule::cast_cone_angle)](entt::entity who) {
                    auto const& there = m.place(who);
                    return !spells::within_angle(middle->orientation, there.x - middle->x, there.y - middle->y, angle);
                });
            // The nearest first, and no more than it takes are looked at through the walls.
            std::ranges::sort(all, {}, [&](entt::entity who) { return std::tuple{apart(m.place(who), *middle), m.ref(who).guid}; });
            auto const most = spell.max_targets == 0 ? most_reached : std::min(std::size_t{spell.max_targets}, most_reached);
            bool const walls = looks(spell, it.triggered);
            last = {.around = around, .radius = radius, .all = {}};
            for (auto const who : all)
                if (last.all.size() < most && (!walls || in_line_of_sight(m, *middle, m.place(who))))
                    last.all.push_back(who);
        }
        for (auto const who : last.all)
        {
            auto at = std::ranges::find(out, who, &Reached::who);
            if (at == out.end())
                at = out.insert(at, {.who = who});
            at->effects = static_cast<std::uint8_t>(at->effects | 1U << i);
        }
    }
    std::ranges::sort(out, {}, [&](Reached const& one) { return m.ref(one.who).guid; });
    return out;
}

Jumps jumps_of(MapCopy const& m, Leaves const& it)
{
    auto const& spell = it.spell;
    Jumps out;
    spells::Jumping rule;
    for (std::size_t i = 0; i < spell.effect.size(); ++i)
        if (auto const its = spells::jumping_of(spell, i))
        {
            if (!rule)
                rule = its;
            out.effects = static_cast<std::uint8_t>(out.effects | 1U << i);
        }
    if (!rule)
        return out;
    out.heals = rule.heals;
    auto most = std::int32_t{rule.most};
    auto left = static_cast<double>(rule.left);
    if (it.how.modifiers != nullptr)
    {
        most = it.how.modifiers->apply(spell, spells::Op::jumps, most);
        left = it.how.modifiers->apply(spell, spells::Op::each_jump, left);
    }
    auto const yards = spells::jump_distance(m.shared().version, rule.heals, yards_of(m, Rule::cast_jump_distance));
    bool const walls = looks(spell, it.triggered);
    auto const& here = m.place(it.caster);
    auto const first = it.on == entt::null ? it.caster : it.on;
    std::vector<entt::entity> had{first};
    double now = 1;
    while (static_cast<std::int32_t>(had.size()) < most)
    {
        auto const& before = m.place(had.back());
        auto const& from = rule.from_caster ? here : before;
        auto all = rule.heals ? friends_near(m, it.caster, first, before, yards) : those_near(m, it.caster, before, yards);
        std::erase_if(all, [&](entt::entity who) {
            auto const& there = m.place(who);
            return std::ranges::contains(had, who) || (rule.heals && lacks(m, who) <= 0) || (rule.from_caster && !within(there, here, yards + size_of(m, who))) ||
                   (rule.in_front && !spells::within_angle(here.orientation, there.x - here.x, there.y - here.y, 180));
        });
        std::ranges::sort(all, {}, [&](entt::entity who) { return std::tuple{rule.heals ? -lacks(m, who) : 0, apart(m.place(who), from), m.ref(who).guid}; });
        auto const next = std::ranges::find_if(all, [&](entt::entity who) { return !walls || in_line_of_sight(m, from, m.place(who)); });
        if (next == all.end())
            break;
        now *= left;
        had.push_back(*next);
        out.all.push_back({.to = *next, .left = now});
    }
    return out;
}

} // namespace cm::map::world
