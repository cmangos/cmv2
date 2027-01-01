// SPDX-License-Identifier: MIT
// What a place gives of experience to who discovers it, by its level and by that of who does. Read on some 2,700 discoveries on official servers, of 1.x,
// 2.x and 3.x: all follow this. That of a place far below was seen in 2.x and 3.x only.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/link/Expansion.h>

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>

namespace cm::rewards
{

using ExploreTable = std::map<std::uint32_t, std::uint32_t>; // what a place is worth, by its level
// A text of ours (data/explore_experience.txt), for each version.
[[nodiscard]] cm::expected<std::array<ExploreTable, link::expansion_count>, std::string> read_explore_table(std::string_view text);

struct ExploreTerms // rules of the game: xp.explore_*
{
    double above = 0; // so many levels above the place, it is worth all
    double below = 0; // it counts for so many levels above its discoverer at most
    double loss = 0;  // of a hundred, for each level beyond `above`
    double least = 0; // of a hundred
};
// 0 for a place that has no level. A level beyond the table is worth its last.
[[nodiscard]] std::uint32_t experience_of_place(ExploreTable const& table, ExploreTerms const& terms, std::int32_t place_level, std::uint8_t level);

} // namespace cm::rewards
