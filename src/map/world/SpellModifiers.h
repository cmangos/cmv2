// SPDX-License-Identifier: MIT
// What its auras, its talents and its glyphs change of a player's spells: made again when they change; its client is told what is new, for its
// own numbers.
#pragma once

#include "game/spells/Modifiers.h"
#include "map/world/MapCopy.h"

namespace cm::map::world
{

// Null: nothing changes them.
[[nodiscard]] spells::Modifiers const* modifiers_of(MapCopy const& m, entt::entity who);
void refresh_modifiers(MapCopy& m, entt::entity who);
void tell_modifiers(MapCopy& m, entt::entity who); // what changed since it was last told

} // namespace cm::map::world
