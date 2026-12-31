// SPDX-License-Identifier: MIT
// Whom a spell for a group reaches, among those who are here: game/spells/Allies.h says who may be, the world who is.
//
// Looked for when the spell ends, once, in the list of the group (Groups.h). Those behind a wall are left out, last: it is what costs the most. So are those that who
// casts may not help: of the other side, or its enemy in a duel.
#pragma once

#include "game/spells/Formulas.h"
#include "gamedata/Spells.h"
#include "map/world/MapCopy.h"

#include <cstdint>
#include <vector>

namespace cm::map::world
{

// As a friend: of its side, and not one it may strike.
[[nodiscard]] bool may_help(MapCopy const& m, entt::entity who, entt::entity whom);

struct Reached
{
    entt::entity who = entt::null; // who casts too, if it is one of them
    std::uint8_t effects = 0;      // that it gets because it is of the group: a bit each
};
// `on`: the unit it is cast on, or null: who casts. In no order that matters but always the same: by GUID.
[[nodiscard]] std::vector<Reached> allies_reached(MapCopy const& m, entt::entity caster, entt::entity on, gamedata::Spell const& spell, spells::Caster const& how, bool triggered);

} // namespace cm::map::world
