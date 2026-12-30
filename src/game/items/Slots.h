// SPDX-License-Identifier: MIT
// The places of a character's own inventory that are the same in the three versions, by the clients' numbers: what it wears, its bags, its
// backpack. The bank, its bags and the keys come after, each version at its own numbers (Holdings).
#pragma once

#include <cstdint>

namespace cm::items::slot
{

inline constexpr std::uint8_t head = 0;
inline constexpr std::uint8_t neck = 1;
inline constexpr std::uint8_t shoulders = 2;
inline constexpr std::uint8_t body = 3;
inline constexpr std::uint8_t chest = 4;
inline constexpr std::uint8_t waist = 5;
inline constexpr std::uint8_t legs = 6;
inline constexpr std::uint8_t feet = 7;
inline constexpr std::uint8_t wrists = 8;
inline constexpr std::uint8_t hands = 9;
inline constexpr std::uint8_t finger_1 = 10;
inline constexpr std::uint8_t finger_2 = 11;
inline constexpr std::uint8_t trinket_1 = 12;
inline constexpr std::uint8_t trinket_2 = 13;
inline constexpr std::uint8_t back = 14;
inline constexpr std::uint8_t main_hand = 15;
inline constexpr std::uint8_t off_hand = 16;
inline constexpr std::uint8_t ranged = 17;
inline constexpr std::uint8_t tabard = 18;
inline constexpr std::uint8_t equipment_end = 19;
inline constexpr std::uint8_t bag_start = 19;
inline constexpr std::uint8_t bag_end = 23;
inline constexpr std::uint8_t backpack_start = 23;
inline constexpr std::uint8_t backpack_end = 39;
inline constexpr std::uint8_t own_end = 150; // past the last of any version: the currencies of 3.3.5a

} // namespace cm::items::slot
