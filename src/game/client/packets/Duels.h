// SPDX-License-Identifier: MIT
// A duel, as its two clients are told of it: the same in the three versions.
//
//   SMSG_DUEL_REQUESTED     u64 GUID of the flag, u64 who asks: to both
//   CMSG_DUEL_ACCEPTED      u64 GUID of the flag
//   CMSG_DUEL_CANCELLED     u64 GUID of the flag: refused, or given up
//   SMSG_DUEL_COUNTDOWN     u32 ms before it begins
//   SMSG_DUEL_OUTOFBOUNDS   empty: ten seconds to come back
//   SMSG_DUEL_INBOUNDS      empty
//   SMSG_DUEL_COMPLETE      u8 1: it is over; 0: it was called off
//   SMSG_DUEL_WINNER        u8 1: the other fled; the name of the winner, the name of the other, each with its zero: to all around
//   SMSG_GAMEOBJECT_DESPAWN_ANIM   u64 GUID of the flag
//
// For who sends them:
//   - The client of who asks accepts at once, by itself: it means nothing. It challenges with the first spell of its book whose first effect
//     is 83.
//   - A client that does not see who asks shows nothing, and never answers.
//   - The countdown once a duel, and never below 1000: a client then counts for ever.
//   - The two may strike each other once PLAYER_DUEL_ARBITER is the same for both, and PLAYER_DUEL_TEAM not 0.
#pragma once

#include <cm/bytes/Expected.h>

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cm::client
{

[[nodiscard]] std::vector<std::uint8_t> write_duel_requested(std::uint64_t flag, std::uint64_t from);
[[nodiscard]] std::vector<std::uint8_t> write_duel_countdown(std::uint32_t ms);
[[nodiscard]] std::vector<std::uint8_t> write_duel_complete(bool fought);
[[nodiscard]] std::vector<std::uint8_t> write_duel_winner(bool fled, std::string_view winner, std::string_view loser);
[[nodiscard]] cm::expected<std::uint64_t, std::string> read_duel_answer(std::span<const std::uint8_t> body); // accepted, or cancelled

} // namespace cm::client
