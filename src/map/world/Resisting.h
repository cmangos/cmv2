// SPDX-License-Identifier: MIT
// Whether a spell of magic lands on who may be harmed by it, and what of its damage is resisted: the characteristics of the two, brought to the one place
// that knows the chances (game/combat/Magic.h). Nobody else asks it.
//
// The spells that strike with a weapon are not settled here.
#pragma once

#include "game/client/packets/Spells.h"
#include "game/spells/Formulas.h"
#include "gamedata/Spells.h"
#include "map/world/MapCopy.h"

#include <cstdint>
#include <optional>

namespace cm::map::world
{

// Settled when it leaves. Nothing: it lands.
struct Target
{
    bool hostile = true;
    bool immune = false; // to the whole of it: Immunities.h
};
[[nodiscard]] std::optional<client::Miss> missed_by(MapCopy& m, entt::entity caster, entt::entity on, gamedata::Spell const& spell, spells::Caster const& how, Target const& target);

// The share of this blow, or of this tick, settled when it arrives. `caster` may be gone (entt::null): its level is known, no longer what it leaves out.
[[nodiscard]] double share_resisted(MapCopy& m, entt::entity caster, std::uint8_t caster_level, entt::entity on, gamedata::Spell const& spell);

} // namespace cm::map::world
