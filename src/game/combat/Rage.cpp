// SPDX-License-Identifier: MIT
#include "game/combat/Rage.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace cm::combat
{

namespace
{

// 3.x, up to 46, read level by level: the curve of the higher ones is up to a third above. From 1 to 4, hardly seen.
constexpr std::array<double, 46> low_levels{
    2.5,   5.0,   7.5,   10.0,  12.8,  14.9,  17.8,  20.2,  23.2,  27.5,  //  1 to 10
    31.7,  35.3,  38.8,  42.6,  46.2,  50.1,  52.8,  56.7,  60.1,  63.2,  // 11 to 20
    66.9,  70.3,  74.0,  78.0,  82.0,  86.0,  89.7,  93.3,  96.7,  100.1, // 21 to 30
    103.8, 107.6, 111.0, 114.0, 118.3, 122.4, 126.6, 131.0, 135.7, 140.9, // 31 to 40
    145.6, 150.5, 156.3, 162.4, 168.0, 172.0,                             // 41 to 46
};

std::uint32_t tenths(double rage) noexcept
{
    return rage > 0 ? static_cast<std::uint32_t>(std::lround(std::min(rage * 10, 100000.0))) : 0;
}

} // namespace

double rage_conversion(Expansion version, std::int32_t level) noexcept
{
    auto const at = std::max(level, 1);
    if (version >= Expansion::wotlk && static_cast<std::size_t>(at) <= low_levels.size())
        return low_levels[static_cast<std::size_t>(at) - 1];
    auto const curve = [](double l) { return (0.0091107836 * l * l) + (3.225598133 * l) + 4.2652911; };
    constexpr double ten_levels = 1.65; // what ten levels multiply it by, above 70
    return at <= 70 ? curve(at) : curve(70) * std::pow(ten_levels, (at - 70) / 10.0);
}

std::uint32_t rage_of_striking(Expansion version, std::int32_t level, RageStrike const& strike) noexcept
{
    auto const by_damage = 7.5 * std::max(0.0, strike.damage) / rage_conversion(version, level);
    if (version < Expansion::tbc)
        return tenths(by_damage);
    auto const by_time = strike.weapon_ms / 1000.0 * 3.5 * (strike.critical ? 2 : 1) * (strike.off_hand ? 0.5 : 1);
    return tenths(std::min((by_damage + by_time) / 2, by_damage * 2));
}

std::uint32_t rage_of_being_struck(Expansion version, std::int32_t own_level, std::int32_t striker_level, double damage) noexcept
{
    if (version < Expansion::wotlk)
        return tenths(2.5 * damage / rage_conversion(version, own_level));
    return tenths(1.25 * damage / rage_conversion(version, striker_level));
}

std::uint32_t after_a_parry(std::uint32_t left_ms, std::uint32_t swing_ms) noexcept
{
    auto const fifth = swing_ms / 5;
    if (left_ms <= fifth)
        return left_ms;
    return std::max(fifth, left_ms - std::min(left_ms, 2 * fifth));
}

} // namespace cm::combat
