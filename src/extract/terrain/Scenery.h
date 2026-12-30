// SPDX-License-Identifier: MIT
// terrain/models.cmm and terrain/<map>.cmp: each building and each object that stands on the maps, once, and where they stand
// (src/terrain/Models.h, Scenery.h). A model that lacks or is damaged is said, and stops nothing: where a building of it stands, the server
// knows that it does not know.
#pragma once

#include "extract/images/Making.h"
#include "extract/terrain/WorldFiles.h"

namespace cm::extract
{

struct MapScenery
{
    std::uint32_t map = 0;
    std::vector<Placed> placed;
};

// `zones`: that each area is in.
[[nodiscard]] Done make_scenery(PartContext const& context, LiquidKinds const& kinds, std::map<std::uint16_t, std::uint16_t> const& zones, std::vector<MapScenery> maps);

} // namespace cm::extract
