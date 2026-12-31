// SPDX-License-Identifier: MIT
#include "map/world/Groups.h"

#include "map/world/AreaAuras.h"
#include "map/world/Chat.h"
#include "map/world/Shared.h"

#include <algorithm>
#include <unordered_map>
#include <utility>
#include <vector>

namespace cm::map::world
{

namespace
{

struct Here // by group: of the map
{
    std::unordered_map<std::uint32_t, std::vector<GroupMember>> groups;
};

void put_in(MapCopy& m, entt::entity who, Grouped const& its)
{
    if (its.group == 0)
        return;
    auto& members = m.registry().ctx().emplace<Here>().groups[its.group];
    auto const guid = m.ref(who).guid;
    members.insert(std::ranges::lower_bound(members, guid, {}, &GroupMember::guid), {.guid = guid, .entity = who, .subgroup = its.subgroup});
}

void take_out(MapCopy& m, entt::entity who)
{
    auto const* const its = m.registry().try_get<Grouped>(who);
    auto* const here = m.registry().ctx().find<Here>();
    if (its == nullptr || here == nullptr)
        return;
    auto const at = here->groups.find(its->group);
    if (at == here->groups.end())
        return;
    std::erase_if(at->second, [who](GroupMember const& one) { return one.entity == who; });
    if (at->second.empty())
        here->groups.erase(at);
}

void comes(MapCopy& m, entt::entity who)
{
    if (auto const* const its = m.registry().try_get<Grouped>(who))
        put_in(m, who, *its);
}

} // namespace

void set_group(MapCopy& m, entt::entity who, Grouped const& its, bool leads)
{
    auto const before = m.registry().get_or_emplace<Grouped>(who);
    take_out(m, who);
    m.registry().get<Grouped>(who) = its;
    put_in(m, who, its);
    if (before.group != its.group)
        m.look_again(who); // it sees some ghosts, or no more
    auto const flags = m.get(who, client::Field::PLAYER_FLAGS);
    m.set(who, client::Field::PLAYER_FLAGS, leads ? flags | player_flag::leads_a_group : flags & ~player_flag::leads_a_group, {});
    if (before.group != its.group || before.subgroup != its.subgroup)
        group_changed(m, who);
}

bool same_group(MapCopy const& m, entt::entity a, entt::entity b)
{
    auto const* const its = m.registry().try_get<Grouped>(a);
    auto const* const other = m.registry().try_get<Grouped>(b);
    return its != nullptr && other != nullptr && its->group != 0 && its->group == other->group;
}

bool same_subgroup(MapCopy const& m, entt::entity a, entt::entity b)
{
    return same_group(m, a, b) && m.registry().get<Grouped>(a).subgroup == m.registry().get<Grouped>(b).subgroup;
}

std::span<GroupMember const> group_here(MapCopy const& m, entt::entity who)
{
    auto const* const its = m.registry().try_get<Grouped>(who);
    auto const* const here = m.registry().ctx().find<Here>();
    if (its == nullptr || here == nullptr)
        return {};
    auto const at = here->groups.find(its->group);
    return at == here->groups.end() ? std::span<GroupMember const>{} : std::span<GroupMember const>{at->second};
}

void groups(Subjects& to)
{
    to.carries<Grouped>();
    to.lands(&comes);
    to.departs(&take_out);
    to.leaves(&take_out);
}

} // namespace cm::map::world
