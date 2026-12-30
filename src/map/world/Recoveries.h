// SPDX-License-Identifier: MIT
// When a player may cast a spell again: kept with it, away from the world too, by the hour of the server.
#pragma once

#include "game/spells/Cooldowns.h"
#include "gamedata/Spells.h"
#include "map/world/MapCopy.h"

namespace cm::map::world
{

[[nodiscard]] spells::Time time_of(Clock::time_point at);
[[nodiscard]] spells::Cooldowns& cooldowns_of(MapCopy& m, entt::entity who); // a player's
[[nodiscard]] spells::Cooldowns const& cooldowns_of(MapCopy const& m, entt::entity who);
// Of its caster, that may be gone: a spell that recovers from the end of its aura does from now on.
void aura_ended(MapCopy& m, std::uint64_t caster, gamedata::Spell const& spell);

} // namespace cm::map::world
