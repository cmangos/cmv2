// SPDX-License-Identifier: MIT
// What the players say around them: heard by the distance; its language goes with it, each client makes what it can of it. What is said to a
// group, a guild or one far away is the social service's.
#pragma once

#include "map/world/MapCopy.h"

#include <string>
#include <string_view>

namespace cm::map::world
{

// The bits of PLAYER_FLAGS that several subjects know.
namespace player_flag
{
inline constexpr std::uint32_t leads_a_group = 0x01;
inline constexpr std::uint32_t afk = 0x02;
inline constexpr std::uint32_t dnd = 0x04;
inline constexpr std::uint32_t game_master = 0x08; // it shows itself as one: <GM> over its head
inline constexpr std::uint32_t ghost = 0x10;
inline constexpr std::uint32_t low_level_raids = 0x00010000; // 3.3.5a: its client shows the box ticked. In 2.4.3 this bit is another's
} // namespace player_flag

struct Away
{
    std::string text; // what it says while it is
};

// A line of the server, to it alone.
void system_line(MapCopy const& m, entt::entity to, std::string_view text);
// False: it is silenced, and was told so.
[[nodiscard]] bool may_speak(MapCopy const& m, entt::entity who);
// The sessions of those within `range`, its own too; of one side, or of both.
[[nodiscard]] std::vector<std::uint64_t> hearers(MapCopy const& m, entt::entity of, float range, std::optional<link::Faction> side = {});

} // namespace cm::map::world
