// SPDX-License-Identifier: MIT
// The groups of players. The social service asks for each change, and has looked before whether it may be; who may do what is decided
// here, on what the disk says, one change after the other:
//
//   the leader        everything
//   an assistant      of a raid: takes somebody in, or out, moves the members, gives the two roles
//   anyone            leaves
//
//   sizes             5 in a party; 40 in a raid, 5 in each of its subgroups
//   one group each    a character that has one joins no other
//   two at least      a group of two that loses one is no more
//   the leader goes   the lead goes to the member the social service proposes, otherwise to the first who joined among those that a map
//                     has; to an assistant before the others, in a raid. Nobody plays: likewise, among all of them
//   who quits         the game leaves its party with it, in the versions where it does (who_quits_leaves_its_party); never a raid
//
// A group stays when nobody of it plays. Its version goes up by one with each change, and each change is told (News.h).
//
// In the writer's transactions, except what reads.
#pragma once

#include "vault/db/News.h"

#include <cm/bytes/Expected.h>
#include <cm/link/msg/SocialGroup.h>
#include <cm/link/msg/SocialStore.h>
#include <cm/store/Database.h>
#include <cm/store/Error.h>

#include <cstdint>
#include <map>
#include <span>
#include <string>

namespace cm::vault
{

[[nodiscard]] cm::expected<link::msg::GroupEditResult, store::Error> edit_group(store::Database& db, News& news, link::msg::GroupEdit const& asked);

// Those of this realm that there are, by their numbers. The members in the order they joined.
[[nodiscard]] cm::expected<std::map<std::uint32_t, link::msg::GroupMirror>, store::Error> groups_of(
    store::Database& db, std::int64_t realm, std::span<std::uint32_t const> groups);

// Parts of what is done to a character (Characters.h), in the same transaction.
// (Of the last write of one who left the game: Saves.h.)
[[nodiscard]] cm::expected<void, store::Error> group_member_quit(store::Database& db, News& news, std::int64_t character);
[[nodiscard]] cm::expected<void, store::Error> group_member_deleted(store::Database& db, News& news, std::int64_t character);
[[nodiscard]] cm::expected<void, store::Error> group_member_renamed(
    store::Database& db, News& news, std::int64_t character, std::string const& name);

} // namespace cm::vault
