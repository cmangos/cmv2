// SPDX-License-Identifier: MIT
// terrain/<map>.cmt, a file for each map of the client: its ground, its water, its areas, where its buildings are
// (src/terrain/Format.h). A map that is one building has a file too, that says so. With them, terrain/models.cmm and terrain/<map>.cmp:
// the buildings and the objects that stand there (Scenery.h).
#pragma once

#include "extract/Part.h"

namespace cm::extract
{

[[nodiscard]] PartResult make_terrain(PartContext const& context);

} // namespace cm::extract
