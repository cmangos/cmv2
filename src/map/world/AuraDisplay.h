// SPDX-License-Identifier: MIT
// How the auras of a unit are shown and told, by version: Auras.h says which.
#pragma once

#include "map/world/MapCopy.h"

#include <cstdint>

namespace cm::map::world
{

struct Auras;

// The first that is free for such an aura; Aura::no_slot: none, it is not shown.
[[nodiscard]] std::uint8_t free_slot(Auras const& auras, bool harmful);
// Its form: what it looks like, the power it has.
void show_form(MapCopy& m, entt::entity who);
void show_looks(MapCopy& m, entt::entity who); // of its form, or of what somebody made of it
// What changed since its clients were last told.
void show_auras(MapCopy& m, entt::entity who);

} // namespace cm::map::world
