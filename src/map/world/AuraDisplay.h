// SPDX-License-Identifier: MIT
// How the auras of a unit are shown and told, by version: Auras.h says which.
#pragma once

#include "map/world/MapCopy.h"

namespace cm::map::world
{

// Its form: what it looks like, the power it has.
void show_form(MapCopy& m, entt::entity who);
// What changed since its clients were last told.
void show_auras(MapCopy& m, entt::entity who);

} // namespace cm::map::world
