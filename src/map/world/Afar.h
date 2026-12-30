// SPDX-License-Identifier: MIT
// What is known of a player by those who do not see it: its friends, its group, its guild. And what the social service says of it, that all
// who see it know.
#pragma once

#include "map/world/MapCopy.h"

namespace cm::map::world
{

// Its facts() are no longer those that were told.
void changed(MapCopy const& m, entt::entity who);
[[nodiscard]] link::msg::GameFacts facts(MapCopy const& m, entt::entity who);
[[nodiscard]] World::Afar afar_of(MapCopy const& m, entt::entity who);
void set_guild(MapCopy& m, entt::entity who, std::uint32_t guild, std::uint8_t rank);
void set_group(MapCopy& m, entt::entity who, std::uint32_t group, bool leads);
[[nodiscard]] bool same_group(MapCopy const& m, entt::entity a, entt::entity b);

} // namespace cm::map::world
