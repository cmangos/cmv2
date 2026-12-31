// SPDX-License-Identifier: MIT
// What its auras and its talents set off by themselves ("procs") when it strikes, is struck, casts, heals, kills: which, and how likely, is in game/spells/Procs.h;
// here, when it is asked, and what is then done.
//
//   asked     of the two, who does it first: just before a blow is told (so also of one that misses); once a spell that strikes nobody has landed, or a tick has
//             healed; once a spell left; at a death; every five seconds
//   instant   those the client marks so are done there and then: before the blow is told
//   the rest  waits for the next batch of the official servers: the rule proc.delay after a spell; after a blow of a weapon, that and up to as much again. Whom it
//             is for is looked at again then: one that harms needs somebody it may strike, a duel may be over
//   told      SMSG_SPELL_GO alone, without a start, when the client's data name what the aura casts; else, as what the world casts, with one. What it does to who casts comes before it, as for any cast
//   charges   an aura that counts them has them from its cast. One is gone as soon as something is set off, so that it is not spent twice; the aura goes with its
//             last one, once what it set off is done. spend_a_charge() is the one door
//
// An effect that a better aura puts out, a passive that asks for another form or another weapon set nothing off. What an aura sets off that is not done here yet
// is not done, and the log says so once.
// Not here yet: what a weapon's enchantment or a poison sets off; damage that ends a fear; extra swings.
#pragma once

#include "map/world/MapCopy.h"

#include <cstdint>

namespace cm::map::world
{

// Some came, went, or are worth something else: refresh_modifiers() says so, that settle() calls.
void its_auras_changed(MapCopy& m, entt::entity who);
// One less of this aura, that counts them; without any left it ends. False: it is not there, or counts none.
bool spend_a_charge(MapCopy& m, entt::entity who, std::uint32_t aura);

} // namespace cm::map::world
