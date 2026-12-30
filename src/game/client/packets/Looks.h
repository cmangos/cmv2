// SPDX-License-Identifier: MIT
// What a player chooses to show: a title, its helm, its cloak. None is answered: its client waits for the fields.
//
//   CMSG_SET_TITLE                       2.4.3+: i32 the bit of the title; -1: none
//   SMSG_TITLE_EARNED                    2.4.3+: u32 the bit, u32 1 won, 0 lost. A line of its chat alone: the field of those it has says the rest.
//                                        Never a bit its client has no title for: 2.4.3's ends
//   CMSG_TOGGLE_HELM, CMSG_TOGGLE_CLOAK    before 3.3.5a: empty: the other way than now
//   CMSG_SHOWING_HELM, CMSG_SHOWING_CLOAK  3.3.5a: u8 1 shown, 0 hidden: whatever it is now
#pragma once

#include <cm/bytes/Expected.h>

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace cm::client
{

namespace looks_flag // PLAYER_FLAGS, in the three versions
{
inline constexpr std::uint32_t no_helm = 0x400;
inline constexpr std::uint32_t no_cloak = 0x800;
} // namespace looks_flag

[[nodiscard]] cm::expected<std::int32_t, std::string> read_set_title(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_title_earned(std::uint32_t bit, bool earned);
[[nodiscard]] cm::expected<bool, std::string> read_showing(std::span<const std::uint8_t> body);

// The tests' client.
[[nodiscard]] std::vector<std::uint8_t> write_set_title(std::int32_t bit);

} // namespace cm::client
