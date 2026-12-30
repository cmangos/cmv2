// SPDX-License-Identifier: MIT
// What the factions think of a player. Each begins with a base, by its race and its class, that its client knows as well; what is kept is the
// difference, as its client is told it:
//
//   a row        (character_reputation) for each that is no more as it began: its difference, its flags (gamedata::reputation_flag)
//   the war      follows the reputation, by the client's own rule, which it applies without a word: below unfriendly there is war, whoever forbids
//                it; from there on, a better rank makes peace, even when its player had declared the war. Without war, it could not strike them
//   its player   says who is at war, inactive, watched, among those of its list. Refused: a war where peace is forced, peace with who hates it
//
// Without the client's data nothing is known: the rows are kept, its client has an empty list, and nothing of it changes.
//
// Not there yet: what is won with one faction and goes to its friends; a creature and what it makes of a player.
#pragma once

#include "gamedata/Factions.h"
#include "map/world/MapCopy.h"

#include <cstdint>

namespace cm::map::world
{

struct Standing
{
    std::int32_t base = 0;
    std::int32_t change = 0;
    std::uint8_t flags = 0;
    [[nodiscard]] std::int64_t total() const noexcept { return std::int64_t{base} + change; }
};
inline constexpr std::int64_t least_reputation = -42'000;
inline constexpr std::int64_t most_reputation = 42'999;
inline constexpr std::uint32_t unfriendly = 2;

// From 0, hated, by 1 hostile, 2 unfriendly, 3 neutral, 4 friendly, 5 honoured, 6 revered, to 7, exalted.
[[nodiscard]] std::uint32_t reputation_rank(std::int64_t total) noexcept;

[[nodiscard]] Standing standing_with(MapCopy const& m, entt::entity who, gamedata::Faction const& faction);
// By the number of a faction. One nobody knows: what its row says, from 0.
[[nodiscard]] std::uint32_t faction_rank(MapCopy const& m, entt::entity who, std::uint32_t faction);
// Its reputation is now this one in all, or the nearest there may be; its client is told. Not in Step::send.
void set_reputation(MapCopy& m, entt::entity who, gamedata::Faction const& faction, std::int64_t total);

} // namespace cm::map::world
