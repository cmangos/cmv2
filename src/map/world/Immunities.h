// SPDX-License-Identifier: MIT
// What the auras of a player keep away from it, as they are now; what goes away when one of them comes; and how long what holds it may. The rules are in
// game/spells/Immunities.h and Diminishing.h: nobody else of the world asks them.
//
//   when a spell leaves    stopped whole: "immune" in SMSG_SPELL_GO. Some of its effects alone: the others leave
//   when it arrives        asked again, for an immunity that came meanwhile: SMSG_SPELLORDAMAGE_IMMUNE then
//   when one is put        purge(), after it: they go in the same packet as it comes (3.3.5a), by their slots
//   the flag               0x80000000 of the unit while an immunity of schools that helps is there: the shields, not Cyclone nor Banish (measured, 3.x)
#pragma once

#include "game/spells/CastResult.h"
#include "game/spells/Immunities.h"
#include "map/world/MapCopy.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace cm::map::world
{

[[nodiscard]] std::vector<spells::Immunity> immunities_of(MapCopy const& m, entt::entity who);
// `effects`: those for this one, a bit each. `hostile`: who casts it may strike this one.
[[nodiscard]] spells::Stopped stopped_by_immunity(MapCopy const& m, entt::entity caster, entt::entity on, gamedata::Spell const& spell, std::uint8_t effects, bool hostile);
// For a strike of a weapon, a tick: to the damage of these schools. `by`: the spell of the tick.
[[nodiscard]] bool immune_to_damage(MapCopy const& m, entt::entity who, std::uint8_t schools, gamedata::Spell const* by = nullptr);
// For who checks a cast: `immune` when the spell would rather not be cast than do nothing (a paladin's shield on one that had it a moment ago), else `none`.
[[nodiscard]] spells::CastResult immunity_refusal(MapCopy const& m, entt::entity caster, entt::entity on, gamedata::Spell const& spell, std::uint8_t effects, bool hostile);
// A tick, or a spell that arrived.
void tell_immune(MapCopy const& m, entt::entity caster, entt::entity on, std::uint32_t spell, bool tick);

// The harmful auras that `spell` rids of, now that it is there. True: some went; the caller settles.
bool purge(MapCopy& m, entt::entity who, gamedata::Spell const& spell);

// How long a harmful aura holds this one, both being players: `ms` is as its caster would have it. 0: not at all, it is immune to it by now.
// `by_chance`: another aura or an item cast it.
[[nodiscard]] std::uint32_t held_for(MapCopy const& m, entt::entity who, gamedata::Spell const& spell, std::uint32_t ms, bool by_chance);
// It was put and holds: it counts, until it goes.
void holds(MapCopy& m, entt::entity who, std::uint32_t aura, gamedata::Spell const& spell, bool by_chance);

} // namespace cm::map::world
