// SPDX-License-Identifier: MIT
// terrain/<map>.cmt, a file for each map of the client: its ground, its water, its areas, where its buildings are
// (src/terrain/Format.h). A map that is one building has a file too, that says so.
#pragma once

#include "extract/Part.h"

namespace cm::extract
{

[[nodiscard]] PartResult make_terrain(PartContext const& context);

} // namespace cm::extract
