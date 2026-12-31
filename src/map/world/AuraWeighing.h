// SPDX-License-Identifier: MIT
// One aura comes on someone who has others, or one leaves: what becomes of each. The rules are those of game/spells/Stacking.h, that knows numbers
// alone; here, those of a unit of the world.
//
//   what is weighed    the amounts as they were put, talents and power and all, of one of a pile. A passive that waits for a form or a weapon weighs
//                      nothing meanwhile
//   to come            put_aura() asks it: refused, in the place of the same one, or with some that leave
//   to be put out      Aura::effects: its other effects are there, shown out in 3.3.5a, and add nothing. settle() weighs them all again: they act again
//                      as soon as the better one is gone. An aura that is beaten keeps the hours of its ticks
//   to be told         what leaves, what comes and what is put out is told at once, when its unit is settled: one packet, by slot, as the official
//                      servers do
#pragma once

#include "map/world/Auras.h"

#include <cstdint>
#include <vector>

namespace cm::map::world
{

struct Welcome
{
    bool refused = false;
    std::uint8_t acting = 0;          // of its effects
    std::uint32_t instead_of = 0;     // the number of the same one, that it begins again as, or whose pile it joins; 0: none
    // The numbers of those whose place it takes. One of its family, of which there is one at a time, leaves first: its slot is free for the one that comes.
    // One that it beats, a lower rank or a weaker effect, leaves once it is there: it comes in another slot. So on the official servers.
    std::vector<std::uint32_t> family{};
    std::vector<std::uint32_t> beaten{};
};
// Nothing is changed. Its slot: the one it would have.
[[nodiscard]] Welcome welcome_of(MapCopy const& m, entt::entity who, Aura const& comes);
// Which of all their effects act now. True: some are not those that did.
bool weigh_again(MapCopy& m, entt::entity who);

} // namespace cm::map::world
