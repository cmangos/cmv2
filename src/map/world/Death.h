// SPDX-License-Identifier: MIT
// To die, to be a ghost, to live again.
//
//   die()       its cast and its auras end, but those that last in death; it stands rooted where it is. It is told how long before it can take its
//               corpse back, and where its graveyard is; then its health falls to 0 in one update with the mark that starts its client's count of
//               six minutes, at the end of which it is released, whatever its client does
//   release()   its corpse is where it was (Bodies.h), itself a ghost at the graveyard: one point of health, faster, walking on water. It waits
//               for a number when there is none for its corpse
//   to live     by its corpse, within reach and once the delay is over: half of its health and its mana, there where it stands; by another player's
//               spell: what the spell gives, there where that one stood; by .revive
//   the delay   none for a first death. Each one that follows soon counts 30 s more, up to two minutes; one is forgotten every 150 s. That is
//               what the official servers told, four times out of five. Who comes back into the world as a ghost waits the longest one: how many
//               times it died is not kept
//   who sees    the living see no ghost. A ghost sees the others, of both sides, and the living once it is by its corpse: then all those around it,
//               as far as anyone sees. A corpse is seen by all
//   kept        who is dead has 0 of health; who is a ghost has a corpse. Written at once. Dead and not released, it is released when it comes back:
//               its client asks for it
//   the graveyard   the nearest that serves its zone and its side, if somebody wrote which do (gamedata/Graveyards.h), else the nearest of its map;
//               without the client's data none is known, and it stays where it died
//   the rules       all these times and distances are those of the original game: a server may have others (rules/Rules.h)
//
// The angel of the graveyards is a creature: not here. Nor the spells that raise their own caster.
#pragma once

#include "gamedata/Spells.h"
#include "map/world/MapCopy.h"

namespace cm::map::world
{

enum class Life : std::uint8_t
{
    alive,
    dead,
    ghost,
};
[[nodiscard]] Life life_of(MapCopy const& m, entt::entity who); // a player

struct Killer // nobody: the world, a command
{
    EntityRef by{};
    std::uint32_t spell = 0;
};
void die(MapCopy& m, entt::entity who, Killer const& killer = {});
void release(MapCopy& m, entt::entity who);
// Nothing when it lives.
struct Restored
{
    std::uint32_t health = 1;
    std::uint32_t mana = 0;
    std::uint32_t energy = 0;
};
void revive(MapCopy& m, entt::entity who, Restored const& with);

// It landed that much lower than it was.
void fall(MapCopy& m, entt::entity who, float height);

// What a spell that raises the dead is cast on: who is dead and not released, or its corpse. entt::null: neither.
[[nodiscard]] entt::entity body_of(MapCopy const& m, std::uint64_t guid);
[[nodiscard]] bool raises_the_dead(gamedata::Spell const& spell) noexcept;
// Its player is asked, wherever it is. `amount`: what this effect of the spell came to.
void offer_life(MapCopy& m, entt::entity caster, entt::entity body, gamedata::Spell const& spell, std::size_t effect, std::int32_t amount);

// Whoever they are: the distance is another matter.
// A ghost since a moment: who saw it die sees it still, wherever it is.
[[nodiscard]] bool fades(MapCopy const& m, entt::entity ghost);
[[nodiscard]] bool may_see(MapCopy const& m, entt::entity viewer, entt::entity what);

} // namespace cm::map::world
