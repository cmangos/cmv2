// SPDX-License-Identifier: MIT
// The calendar of 3.3.5a (link/msg/SocialCalendar.h): what a player asks is done here, in one transaction, if it may be; the answer says who
// must hear what, whether he plays or not.
//
//   an event           of a player: he and those he invites see it. Of a guild: all its members, who sign up; others may be invited.
//                      An announcement: all its members, and nobody answers
//   who changes it     its creator, and the moderators he names. Of a guild: its creator must have the right to change the guild's information
//                      (the ranks are not kept with the client's own right for it)
//   an invitation      waits until who has it answers. A creator is always confirmed, and stays
//   it goes            with its creator when he is deleted or leaves the guild, with the guild; and three months after its day
//
// Dates are compared as they are: a day has one number, and each of its minutes a higher one.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/link/msg/SocialCalendar.h>
#include <cm/store/Database.h>
#include <cm/store/Error.h>

#include <cstddef>
#include <cstdint>
#include <optional>

namespace cm::vault
{

inline constexpr std::int64_t max_events_of_a_player = 30; // those to come, as the client counts them
inline constexpr std::int64_t max_events_of_a_guild = 100;
inline constexpr std::int64_t max_invitations_of_a_player = 100;

[[nodiscard]] cm::expected<link::msg::CalendarDone, store::Error> ask_calendar(store::Database& db, link::msg::CalendarAsk const& asked);

// The same moment with its true weekday; nothing: there is none like it.
[[nodiscard]] std::optional<std::uint32_t> calendar_time(std::uint32_t time);

// Parts of what is done to a character or a guild, in the same transaction. Those who look at their calendar hear nothing: they ask for all of
// it again when their guild changes.
[[nodiscard]] cm::expected<void, store::Error> calendar_deleted(store::Database& db, std::int64_t character);
[[nodiscard]] cm::expected<void, store::Error> calendar_left_guild(store::Database& db, std::int64_t guild, std::int64_t character);

} // namespace cm::vault
