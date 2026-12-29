// SPDX-License-Identifier: MIT
// The commands of the map, and what they answer: this is the one place that says it.
//
//   player.list   who is in the world of a realm, where, by name. Asked every two seconds by a page that shows them
//       {"players": [...], "total": 3000}      total: there are more than were given when `limit` is lower
//       each one:   {"id": 12, "name": "Maria", "level": 7, "race": 1, "class": 4, "gender": 1, "account": "BOB", "entered_at": 1767000000,
//                    "map": 0, "zone": 12, "x": -8949, "y": -132, "z": 84}
//       brief:      {"id": 12, "map": 0, "zone": 12, "x": -8949, "y": -132, "z": 84}, what changes from one second to the next
//     All of these members are always there. race, class, gender, map, zone: as the client numbers them; x, y, z: yards; entered_at:
//     Unix time.
//   player.kick   {"id": 12, "name": "Maria", "account": "BOB", "kicked": true}
//     Its client is cut at once, its character written as when it leaves by itself. Nothing keeps it from coming back (ban.account does).
#pragma once

#include "map/World.h"

#include <cm/admin/Commands.h>

#include <boost/json/object.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace cm::map
{

inline constexpr std::int64_t max_players_told = 10'000;

[[nodiscard]] std::span<const admin::CommandSpec> map_commands() noexcept;

// `entered_at`: in Unix time.
[[nodiscard]] boost::json::object to_json(World::Present const& player, std::string_view account, std::int64_t entered_at);
[[nodiscard]] boost::json::object to_brief_json(World::Present const& player);

} // namespace cm::map
