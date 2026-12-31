// SPDX-License-Identifier: MIT
// Whether a spell lands on who may be harmed by it, and what of its damage is resisted: the characteristics of the two, brought to the one place that knows the
// chances (game/combat/Magic.h). Nobody else asks it. The chances of those that strike with a weapon: WeaponBlows.h.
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

// What is given back of what it cost when it misses, whatever the reason, immunity too: four fifths, for those whose row says so (measured in 3.3.5a: 12 of 60 are
// lost); of a finishing move, what a talent of 3.3.5a says, else nothing.
[[nodiscard]] std::uint32_t given_back(link::Expansion version, gamedata::Spell const& spell, spells::Caster const& how, std::uint32_t cost);

} // namespace cm::map::world
