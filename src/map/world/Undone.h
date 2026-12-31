// SPDX-License-Identifier: MIT
// The spells that are not cast here yet, for some of what they do, or of what they set off, is not done: refused as a whole, never done by halves. Which and why:
// not_done_here() (Spells.h). The log says it, once for each spell.
#pragma once

#include "gamedata/Spells.h"
#include "map/world/MapCopy.h"

#include <string>

namespace cm::map::world
{

// In the log, once for each spell and each map.
void say_undone(MapCopy& m, gamedata::Spell const& spell, std::string const& why);

} // namespace cm::map::world
