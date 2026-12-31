// SPDX-License-Identifier: MIT
// The auras that serve a number of times, and that the casts of who has them use up: Presence of Mind, Clearcasting. Which did, by rules alone: game/spells/Charges.h.
// Those that a blow or another event uses up: Procs.h, that has the one door for both, spend_a_charge().
//
//   when     once SMSG_SPELL_GO is told, never when the cast begins: one that is stopped, or refused at its end, keeps them all
//   not by   what the world casts, or an aura sets off; nor the very spell that put the aura
//   told     the aura as it is then, or gone, and to its player its spells as they were before; no time is told again, none went by
#pragma once

#include "gamedata/Spells.h"
#include "map/world/Casts.h"
#include "map/world/MapCopy.h"

#include <cm/link/Expansion.h>

#include <string>

namespace cm::map
{
class Tables;
}

namespace cm::map::world
{

struct Aura;

// This cast has just been told to all.
void spend_charges(MapCopy& m, entt::entity who, Cast const& cast, gamedata::Spell const& spell);
// Why nothing would ever use up the charges of this aura; empty: something does, or it has none to count.
[[nodiscard]] std::string why_never_spent(gamedata::Spell const& spell, link::Expansion version, Tables const* tables);
// The number its clients show on it: its stacks, or the charges that are left of one that the client's own row gives some. 0: none.
[[nodiscard]] std::uint8_t shown_count(MapCopy const& m, Aura const& aura, gamedata::Spell const& spell);

} // namespace cm::map::world
