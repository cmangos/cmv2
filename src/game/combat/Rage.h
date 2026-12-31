// SPDX-License-Identifier: MIT
// The rage a strike gives, in tenths of a point as the fields count it, and the next strike that a parry brings sooner.
//
//   to who strikes     1.12.1   7.5 x damage / c
//                      since    3.75 x damage / c + a half of the seconds of its weapon x 3.5 (7 for a critical one), the half of it for the other hand;
//                               never more than 15 x damage / c
//   to who is struck   before 3.3.5a   2.5 x damage / c, the c of its own level
//                      3.3.5a          1.25 x damage before the armour / c, the c of the level of who struck
//
// The damage: Damage::for_rage and Damage::raw. The seconds of the weapon are those written on it: haste gives more strikes, not less rage for each.
// c grows with the level: 7.5 at 1, 72 at 20, 148 at 40, 230 at 60, 275 at 70. In 3.3.5a, less at the low levels (2.5 at 1, 63 at 20, 141 at 40), and five
// hundredths more each level above 70: 453 at 80, 527 at 83.
//
// Read in 3.x, where each strike says the rage it gave: of 875,000 of creatures, 95 % within a tenth, levels 5 to 83; the rage of who is struck, on 400 only. 2.4.3: the same formula was
// published for it, with the c of all levels in one curve; nothing seen shows it. 1.12.1: the one everyone uses, with the same c.
#pragma once

#include <cm/link/Expansion.h>

#include <cstdint>

namespace cm::combat
{

using link::Expansion;

[[nodiscard]] double rage_conversion(Expansion version, std::int32_t level) noexcept; // c

struct RageStrike
{
    double damage = 0;           // Damage::for_rage
    std::uint32_t weapon_ms = 0; // written on the weapon
    bool off_hand = false;
    bool critical = false;
};
[[nodiscard]] std::uint32_t rage_of_striking(Expansion version, std::int32_t level, RageStrike const& strike) noexcept;

// `damage`: Damage::raw in 3.3.5a, Damage::for_rage before.
[[nodiscard]] std::uint32_t rage_of_being_struck(Expansion version, std::int32_t own_level, std::int32_t striker_level, double damage) noexcept;

// Who parries strikes sooner: two fifths of its swing are taken off what is left to wait, never below one fifth. The hand that is to strike first.
[[nodiscard]] std::uint32_t after_a_parry(std::uint32_t left_ms, std::uint32_t swing_ms) noexcept;

} // namespace cm::combat
