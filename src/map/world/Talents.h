// SPDX-License-Identifier: MIT
// The talents of a player and, in 3.3.5a, its two sets of them, its glyphs. They live in its rows, as they are now; what they give is in its book,
// as any spell it knows:
//
//   learned     the spell of the rank in the place of the one before, and the spells that one teaches. A rank a trainer sold of a talent's spell
//               stays aside while the talent is gone, and comes back with it
//   forgotten   its book, its skills, its characteristics are again what they were. What it had on a button is not: its client emptied it
//   a set       its talents, its glyphs, its bar. One until a second is bought; from the 40th level it knows the spells that go from one to the other
//   a glyph     a spell too, that it knows while the glyph is in its socket
//
// A talent whose spell does nothing here yet is learned all the same; the log says it once for each. A trainer is what it takes to forget them:
// there is none yet, but for `.resettalents`.
#pragma once

#include "game/spells/CastResult.h"
#include "game/spells/Checks.h"
#include "gamedata/Spells.h"
#include "map/world/MapCopy.h"

#include <cstdint>
#include <optional>

namespace cm::map::world
{

// Of all those of its level; past them, none.
[[nodiscard]] std::uint32_t points_left(MapCopy const& m, entt::entity who);
// What it knows of this spell comes from a talent of its class: learned without asking for the points; forgotten alone. False: no talent of its
// class is this spell, or there is nothing to do.
bool learn_talent_spell(MapCopy& m, entt::entity who, std::uint32_t spell);
bool forget_talent_spell(MapCopy& m, entt::entity who, std::uint32_t spell);
// Those of the set in use.
void forget_talents(MapCopy& m, entt::entity who);
// Its level changed: its points, its sockets. Too many are spent: all are forgotten.
void talents_at_level(MapCopy& m, entt::entity who);

[[nodiscard]] std::uint8_t sets_of_talents(MapCopy const& m, entt::entity who);
void give_sets(MapCopy& m, entt::entity who, std::uint8_t count);
void use_set(MapCopy& m, entt::entity who, std::uint8_t set); // from 0; nothing when it has it not, or uses it already

// Why the glyph of this spell does not go in this socket. None for any other spell.
[[nodiscard]] spells::Refusal glyph_refusal(MapCopy const& m, entt::entity who, gamedata::Spell const& spell, std::uint32_t socket);
void put_glyph(MapCopy& m, entt::entity who, std::uint32_t glyph, std::uint32_t socket); // 0: takes it out

} // namespace cm::map::world
