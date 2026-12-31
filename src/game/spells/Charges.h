// SPDX-License-Identifier: MIT
// The charges of the auras that change the spells of who has them (Presence of Mind, Clearcasting): which of them a cast used up, at its departure.
//
//   used       an aura that changes the spell, by one operation at least that came to something. A cast that is instant by itself keeps a Presence of Mind, a spell
//              that costs nothing a Clearcasting
//   enough     the oldest first; once the cost, or the time, is down to nothing the ones after it are kept: of a Missile Barrage and a Clearcasting on the same
//              Arcane Missiles only the first goes
//   once       a cast takes one charge of an aura, however many operations it changed
//   the time   is that the cast began with: an aura that came meanwhile did not shorten it
//
// The other auras with charges spend them on events: Procs.h. Those that stack too are not counted here: the client says one charge of them, and they do not all end
// the same way.
#pragma once

#include "game/spells/Formulas.h"
#include "game/spells/ProcTable.h"

#include <cstdint>
#include <vector>

namespace cm::spells
{

// An aura whose charges the casts spend, never an event.
[[nodiscard]] bool spent_by_casts(gamedata::Spell const& aura) noexcept;

struct Departure
{
    std::uint32_t cast_ms = 0; // what the cast took, blows left out
    bool paid = true;          // false: cast by an item, or it takes nothing
};
// By Modifiers::add()'s `counted`, each once, the oldest first.
[[nodiscard]] std::vector<std::uint32_t> used_up(gamedata::SpellData const& data, gamedata::Spell const& spell, Caster const& caster, Powers const& powers,
                                                 Departure const& departure);

// Those the client says nothing of, though they serve once: `charges=` in the notes. Before anything else looks at the spells.
void give_charges(gamedata::SpellData& data, ProcNotes const& notes);

} // namespace cm::spells
