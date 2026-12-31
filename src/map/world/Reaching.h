// SPDX-License-Identifier: MIT
// All those a cast reaches when it leaves, and what it does to each: who casts, the unit it is cast on, those it jumps to, those of a group (Allies.h), the enemies
// around (Enemies.h).
//
// Each is settled by itself: one may be immune where another is not, one heal of several may be critical. All are in one SMSG_SPELL_GO. Whom it is cast on comes
// first when it is for others too, then those it jumps to in their order; what it does to who casts is done at once, to each of the others when it gets there: one
// land_spell() for each.
#pragma once

#include "game/client/packets/Spells.h"
#include "map/world/Effects.h"
#include "map/world/Enemies.h"

#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace cm::map::world
{

struct Reaching
{
    std::vector<std::pair<entt::entity, SentSpell>> others; // SentSpell::harmful: it is struck by it, or missed
    std::uint8_t own = 0;    // effects, for who casts: a bit each; not settled here
    double own_left = 1;     // of its amount, when it jumped to who casts
    bool missed = false;     // the unit it is cast on
    std::uint8_t ground = 0; // effects that it lays there (Ground.h)
    Place where{};
};
// `hostile`: the unit it is cast on is an enemy, and is harmed by it. `go`: whom it hits and misses, and the place where it goes, added.
[[nodiscard]] Reaching all_reached(MapCopy& m, Leaves const& it, bool hostile, client::SpellGo& go);
// Where its client aimed, in the world: it may have been on a ship. Nothing: nowhere.
[[nodiscard]] std::optional<Place> aimed_at(MapCopy const& m, client::SpellTargets const& targets);
// To the others: at the next turn, or after its flight to each.
void send_to_others(MapCopy& m, entt::entity who, gamedata::Spell const& spell, Reaching const& reaching);

} // namespace cm::map::world
