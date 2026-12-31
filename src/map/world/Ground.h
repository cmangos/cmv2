// SPDX-License-Identifier: MIT
// An area on the ground, that a spell keeps for a time: a blizzard, a consecration, a flamestrike, a trap of frost. An entity of its own, with its fields and its
// GUID (0xF100), that its client draws by itself from the spell: a "dynamic object". As the official servers do (measured in 3.x, and in 2.x for what is told):
//
//   laid       with the cast, one for each cast whatever the number of its effects; its time is that of SMSG_SPELL_GO, the same number, or its client shows it
//              before the missile lands. The channel that keeps it, if one does, aims at it
//   who        the enemies of who cast it, in sight of its middle; looked at five times in two seconds, first at the next turn. Who comes in has the aura of
//              the spell, that has no time of its own; who goes out loses it, unless another one of the same caster keeps it
//   ticks      its own, the same for all who are in, the first one after a whole period; its amount is made anew each time, with what its caster has by then
//   it ends    when its time is over, after the last tick; when its channel is cut; when who cast it leaves the map. Not when that one dies
#pragma once

#include "game/spells/Formulas.h"
#include "gamedata/Spells.h"
#include "map/world/MapCopy.h"

#include <chrono>
#include <cstdint>
#include <optional>

namespace cm::map::world
{

struct Ground // with it: neither Player, nor Client, nor Sight, nor Auras
{
    float facing = 0;
};

struct Laid
{
    gamedata::Spell const& spell;
    entt::entity caster = entt::null;
    std::uint8_t effects = 0; // a bit each
    Place at{};
    std::uint32_t since_ms = 0; // the time told in SMSG_SPELL_GO
    spells::Caster const& how;
};
// entt::null: it has no time to last.
entt::entity lay(MapCopy& m, Laid const& what);
// Those that this one laid with this spell, when its channel is cut: they end, or that much sooner.
void lift(MapCopy& m, entt::entity caster, std::uint32_t spell);
void shorten_ground(MapCopy& m, entt::entity caster, std::uint32_t spell, std::chrono::milliseconds less);
// Where the last one is that its channel keeps, until it is gone.
[[nodiscard]] std::optional<Place> ground_of_channel(MapCopy const& m, entt::entity caster);

} // namespace cm::map::world
