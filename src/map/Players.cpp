// SPDX-License-Identifier: MIT
#include "map/Players.h"

#include <cm/link/Limits.h>

#include <array>
#include <cmath>

namespace cm::map
{

namespace
{

namespace json = boost::json;
using admin::ArgSpec;
using admin::ArgType;

constexpr ArgSpec realm{.name = "realm", .type = ArgType::integer, .help = "the number of the realm (needed when there are several)",
    .min = link::limits::min_realm_id, .max = link::limits::max_realm_id};
constexpr std::array list_args{
    ArgSpec{.name = "brief", .type = ArgType::boolean, .help = "their numbers and their places only: for who asks often"},
    ArgSpec{.name = "limit", .type = ArgType::integer, .help = "at most this many (default 10000)", .min = 1, .max = max_players_told}, realm};
constexpr std::array kick_args{
    ArgSpec{.name = "character", .type = ArgType::text, .help = "its name, or its number", .required = true, .positional = true, .max_length = 64}, realm};

constexpr std::array<admin::CommandSpec, 2> own{{
    {"player.list", "list the players in the world of a realm", list_args, false},
    {"player.kick", "disconnect a player; its character is written", kick_args, true},
}};
constexpr auto table = admin::with_generic_commands(own);

// A place comes from a client; the world keeps it within the map.
std::int64_t yards(float value)
{
    return std::isfinite(value) ? std::llround(value) : 0;
}

} // namespace

std::span<const admin::CommandSpec> map_commands() noexcept
{
    return table;
}

json::object to_json(World::Present const& player, std::string_view account, std::int64_t entered_at)
{
    auto const& who = player.character.identity;
    return {{"id", std::int64_t{who.guid}}, {"name", who.name}, {"level", player.level}, {"race", std::int64_t{who.race}}, {"class", std::int64_t{who.class_id}},
        {"gender", std::int64_t{who.gender}}, {"account", account}, {"entered_at", entered_at}, {"map", std::int64_t{player.map}},
        {"zone", std::int64_t{player.zone}}, {"x", yards(player.x)}, {"y", yards(player.y)}, {"z", yards(player.z)}};
}

json::object to_brief_json(World::Present const& player)
{
    return {{"id", std::int64_t{player.character.identity.guid}}, {"map", std::int64_t{player.map}}, {"zone", std::int64_t{player.zone}}, {"x", yards(player.x)},
        {"y", yards(player.y)}, {"z", yards(player.z)}};
}

} // namespace cm::map
