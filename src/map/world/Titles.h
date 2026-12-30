// SPDX-License-Identifier: MIT
// The titles of a player, since 2.4.3: those it has, a bit each in its rows (character_bits), and the one it bears, that all read. A title its
// client has no words for is never shown: 2.4.3's would end, or write anything.
#pragma once

#include "gamedata/Titles.h"
#include "map/world/MapCopy.h"

#include <cstdint>

namespace cm::map::world
{

[[nodiscard]] bool has_title(MapCopy const& m, entt::entity who, std::uint32_t bit);
// It has it from now on, or no more: then it bears it no more either. Its client is told. False: it was so already.
bool set_title(MapCopy& m, entt::entity who, gamedata::Title const& title, bool has);

} // namespace cm::map::world
