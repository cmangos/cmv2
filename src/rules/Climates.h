// SPDX-License-Identifier: MIT
// What the weather is like, place by place: the table `weather` of the rules, from data/weather.txt, which says how it is written. What the weather
// does with it is map/world/Weather.h.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/link/Expansion.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>

namespace cm::rules
{

enum class Season : std::uint8_t
{
    spring,
    summer,
    autumn,
    winter,
};
inline constexpr std::size_t season_count = 4;

struct Climate // of a zone, or of a part of one
{
    std::uint32_t state = 1;                    // a number of the clients' Weather table: what it has when it is not fine; 1: always fine
    std::array<double, season_count> chances{}; // of a hundred, by season: how much of the time; 100: always, and that one

    friend bool operator==(Climate const&, Climate const&) = default;
};
using Climates = std::map<std::uint32_t, Climate>; // by the clients' number of the area
using AllClimates = std::array<Climates, link::expansion_count>;
[[nodiscard]] cm::expected<AllClimates, std::string> read_climates(std::string_view text); // that of data/weather.txt

} // namespace cm::rules
