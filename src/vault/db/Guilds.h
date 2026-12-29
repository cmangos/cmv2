// SPDX-License-Identifier: MIT
// The guilds. As for the groups (Groups.h), the social service asks for each change and all is decided here, on what the disk says.
//
//   the master        rank 0: every right, and alone to touch the ranks, to give the guild away, to end it
//   the others        what their rank may do (guild_right), and only to members of a lower rank than theirs
//
//   ranks             5 to 10. The last one goes when nobody has it; a new member begins there
//   one guild each    a character that has one joins no other
//   the master goes   he gives the guild to another first; alone in it, he ends it. His character is deleted: it goes to the highest
//                     rank, and to who joined first among several
//   its name          one of each on a realm, in any case; free again once the guild is no more
//   its log           who invited, joined, was promoted, left...: the last 100
//
// Its version goes up by one with each change, and each change is told (News.h). It has no bank: what is asked about one is `invalid`.
//
// In the writer's transactions, except what reads.
#pragma once

#include "vault/db/News.h"

#include <cm/bytes/Expected.h>
#include <cm/link/msg/SocialStore.h>
#include <cm/store/Database.h>
#include <cm/store/Error.h>

#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cm::vault
{

// How long its texts are at most, in characters: what the clients take.
namespace guild_text
{
inline constexpr std::uint32_t name = 24;
inline constexpr std::uint32_t rank = 15;
inline constexpr std::uint32_t note = 31;
inline constexpr std::uint32_t motd = 128;
inline constexpr std::uint32_t info = 500;
} // namespace guild_text

enum class GuildMade : std::uint8_t
{
    made,
    name_taken,
    name_invalid,
    no_leader,       // no such character on the realm, or a deleted one
    leader_has_one,  // a guild already
    no_number,       // none is left for a guild
};
struct NewGuild
{
    GuildMade result = GuildMade::made;
    std::uint32_t guild = 0;
};
[[nodiscard]] cm::expected<NewGuild, store::Error> create_guild(
    store::Database& db, News& news, std::int64_t realm, std::string_view name, std::int64_t leader, std::int64_t now);
[[nodiscard]] cm::expected<link::msg::GuildEditResult, store::Error> edit_guild(
    store::Database& db, News& news, link::msg::GuildEdit const& asked, std::int64_t now);
// By an administrator. False: there is none.
[[nodiscard]] cm::expected<bool, store::Error> end_guild(store::Database& db, News& news, std::int64_t realm, std::uint32_t guild);

// --- Reads only ---

// Those of this realm that there are, by their numbers. The members by rank, then in the order they joined.
[[nodiscard]] cm::expected<std::map<std::uint32_t, link::msg::GuildMirror>, store::Error> guilds_of(
    store::Database& db, std::int64_t realm, std::span<std::uint32_t const> guilds);
[[nodiscard]] cm::expected<link::msg::GuildLog, store::Error> guild_log(store::Database& db, link::msg::GuildLogQuery const& asked);

struct GuildLine
{
    std::uint32_t guild = 0;
    std::string name;
    std::string leader;
    std::int64_t members = 0;
    std::int64_t created_at = 0;
};
// By name; `only`: this one, by its name in any case.
[[nodiscard]] cm::expected<std::vector<GuildLine>, store::Error> guild_list(
    store::Database& db, std::int64_t realm, std::int64_t limit, std::optional<std::string_view> only = {});

// --- Parts of what is done to a character (Characters.h), in the same transaction ---

[[nodiscard]] cm::expected<void, store::Error> guild_member_deleted(store::Database& db, News& news, std::int64_t character, std::int64_t now);
[[nodiscard]] cm::expected<void, store::Error> guild_member_renamed(
    store::Database& db, News& news, std::int64_t character, std::string const& name);

} // namespace cm::vault
