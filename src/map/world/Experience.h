// SPDX-License-Identifier: MIT
// What a player earns of experience, and the levels it gains by it: one door for whatever gives any. What comes in is what the original game
// gives; what a server gives of it is said here, by xp.rate and by the rate of its kind (rules/Rules.h). Its client is told of what it earned
// first, then of its level.
//
// Nobody rests yet, and no aura gives more.
#pragma once

#include "map/world/MapCopy.h"

#include <cstdint>

namespace cm::map::world
{

struct Earned
{
    enum class By : std::uint8_t
    {
        a_kill,
        a_quest,
        exploring,
    };
    std::uint32_t amount = 0; // of the original game
    By by = By::a_kill;
    std::uint64_t victim = 0; // of a kill
    float group = 1;          // of a kill: what its group made of its share, already in the amount
};
// What it would be given: nothing to the dead, nor to who is of the last level.
[[nodiscard]] std::uint32_t experience_due(MapCopy const& m, entt::entity who, Earned const& earned);
// What it was given. Its client is told of it here, but of what it discovered.
std::uint32_t give_experience(MapCopy& m, entt::entity who, Earned const& earned);

} // namespace cm::map::world
