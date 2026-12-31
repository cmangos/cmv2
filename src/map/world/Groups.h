// SPDX-License-Identifier: MIT
// The groups of the players, as the social service says them: those of one see each other's ghosts, and some spells are for them.
//
// Kept for each group: its members that are on this copy of the map. A spell for a raid looks at forty of them at most, never at the crowd around.
#pragma once

#include "map/world/MapCopy.h"

#include <cstdint>
#include <span>

namespace cm::map::world
{

struct Grouped
{
    std::uint32_t group = 0;   // 0: none
    std::uint8_t subgroup = 0; // of a raid; a party is one
};
struct GroupMember // here
{
    std::uint64_t guid = 0;
    entt::entity entity = entt::null;
    std::uint8_t subgroup = 0;
};

void set_group(MapCopy& m, entt::entity who, Grouped const& its, bool leads);
[[nodiscard]] bool same_group(MapCopy const& m, entt::entity a, entt::entity b);    // a raid as a whole
[[nodiscard]] bool same_subgroup(MapCopy const& m, entt::entity a, entt::entity b); // of the same group
// Those of its group that are here, itself too, by GUID. Nobody: it has none. Good until one comes, goes, or changes of group.
[[nodiscard]] std::span<GroupMember const> group_here(MapCopy const& m, entt::entity who);

} // namespace cm::map::world
