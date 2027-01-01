// SPDX-License-Identifier: MIT
// The weather: rain, snow, sand. It is that of the realm, not of a map: it goes on where nobody is.
//
//   where    a part of a zone may have its own, else that of its zone (rules/Climates.h). The part is known by the terrain; without it, the zone alone, as
//            its client says it
//   what     a state of the client's and a grade, always the same for that state: the official servers have a few, not any number
//   when     every weather.interval, each place at its own moment: begins, gets worse or better by one degree, or stays. On the whole, it is so for as much
//            of the time as the table says
//   told     when it is not what its client has already, and then alone. At once to who has just come to a map or was sent elsewhere on it, else within
//            seconds, as its client does it. A client that comes to a map has a fine weather
//
// A game master may want another one, for a whole zone and a time: .weather. A restart forgets it, and the rest.
#pragma once

#include "game/client/packets/WorldInfo.h"
#include "map/world/MapCopy.h"
#include "rules/Climates.h"
#include "rules/Rules.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <span>

namespace cm::map::world
{

// --- How it goes ---

// The states a place goes through, the lightest first: from what its table says (data/weather.txt).
[[nodiscard]] std::span<const std::uint32_t> degrees_of(std::uint32_t const& state) noexcept;
[[nodiscard]] float grade_of(std::uint32_t state) noexcept;

// Of a degree above the first, each time it may change: rules weather.gets_better and gets_worse.
struct Turns
{
    double better = 0.35;
    double worse = 0.15; // with the other, 1 at most
};
[[nodiscard]] Turns turns_of(rules::Rules const& rules) noexcept;

// Of each time it may change.
struct Odds
{
    double begins = 0; // when it is fine
    double ends = 0;   // when it is at its lightest
};
// So that it is not fine for that share of the time (below 1), with so many degrees.
[[nodiscard]] Odds odds_of(double share, std::size_t degrees, Turns const& turns = {}) noexcept;
// 0: fine. `roll`: from 0 to 1, without it.
[[nodiscard]] std::size_t next_degree(std::size_t now, double share, std::size_t degrees, double roll, Turns const& turns = {}) noexcept;
// One taken at random among all it will ever be.
[[nodiscard]] std::size_t any_degree(double share, std::size_t degrees, double roll, Turns const& turns = {}) noexcept;

[[nodiscard]] rules::Season season_of(std::chrono::system_clock::time_point now); // as the date here, which is the clients'

// --- That of a realm: in Shared ---

struct Weathers
{
    struct Sky // of an area of the table
    {
        std::size_t degree = 0;
        Clock::time_point since; // it could last change then
    };
    struct Wanted // by a game master
    {
        client::Weather weather;
        Clock::time_point until;
    };
    std::map<std::uint32_t, Sky> skies{};
    std::map<std::uint32_t, Wanted> wanted{}; // by zone
    std::function<double()> roll{};           // nothing: the dice
    std::function<rules::Season()> season{};  // nothing: that of today
};

struct Area
{
    std::uint32_t zone = 0; // 0: not known
    std::uint32_t area = 0; // the smallest: the zone itself where it has no part, or where none is known
};
[[nodiscard]] client::Weather weather_of(Shared& shared, Area const& where);

// --- For who tells its client where it is ---

// It is about to be on this map: what its client is to be told, that knows it from then on.
[[nodiscard]] client::Weather weather_at_arrival(MapCopy& m, entt::entity who);
void look_at_the_sky(MapCopy& m, entt::entity who); // its client said its zone
void sky_of_elsewhere(MapCopy& m, entt::entity who); // it is sent to another place of its map

} // namespace cm::map::world
