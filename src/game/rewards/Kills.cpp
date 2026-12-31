// SPDX-License-Identifier: MIT
#include "game/rewards/Kills.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace cm::rewards
{

namespace
{

double base_of(std::uint8_t level, link::Expansion of) noexcept
{
    constexpr double classic = 45;
    constexpr double tbc = 235;
    constexpr double wotlk = 580;
    return 5.0 * level + (of == link::Expansion::classic ? classic : of == link::Expansion::tbc ? tbc : wotlk);
}

// How many levels below one would give nothing, were it not gray before.
int reach_of(std::uint8_t level) noexcept
{
    struct From
    {
        std::uint8_t level;
        int reach;
    };
    constexpr From reaches[]{{60, 17}, {56, 16}, {52, 15}, {48, 14}, {40, 13}, {30, 12}, {20, 11}, {16, 9}, {12, 8}, {10, 7}, {8, 6}};
    for (auto const& one : reaches)
        if (level >= one.level)
            return one.reach;
    return 5;
}

double gap_of(std::uint8_t level, std::uint8_t victim) noexcept
{
    constexpr int most_above = 4;
    if (victim >= level)
        return (20 + std::min(victim - level, most_above)) / 20.0;
    if (is_gray(level, victim))
        return 0;
    auto const reach = reach_of(level);
    return static_cast<double>(std::max(reach - (level - victim), 0)) / reach;
}

std::uint32_t rounded(double value) noexcept
{
    constexpr double of_the_machine = 1e-6; // a half that lost its last bit is still a half
    return static_cast<std::uint32_t>(std::max(0.0, std::floor(value + 0.5 + of_the_machine)));
}

std::optional<double> rate_of(std::size_t members) noexcept
{
    switch (members)
    {
    case 1:
    case 2: return 1;
    case 3: return 1.15;
    case 4: return 1.3;
    case 5: return 1.4;
    default: break;
    }
    return members >= 14 ? std::optional{0.5} : std::nullopt;
}

} // namespace

bool is_gray(std::uint8_t level, std::uint8_t victim) noexcept
{
    if (level <= 5)
        return false;
    auto const last = level < 40 ? level - 5 - level / 10 : level - 9;
    return victim <= last;
}

std::uint32_t experience_alone(std::uint8_t level, Victim const& victim) noexcept
{
    return rounded(base_of(level, victim.of) * gap_of(level, victim.level) * victim.factor);
}

std::optional<std::uint32_t> experience_in_group(std::uint8_t level, std::span<std::uint8_t const> levels, Victim const& victim) noexcept
{
    auto const rate = rate_of(levels.size());
    if (!rate)
        return std::nullopt;
    double sum = 0;
    double gaps = 0;
    for (auto const one : levels)
    {
        sum += one;
        gaps += gap_of(one, victim.level);
    }
    if (sum == 0)
        return std::nullopt;
    auto const gap = std::min(gap_of(level, victim.level), gaps / static_cast<double>(levels.size()));
    return rounded(base_of(level, victim.of) * *rate * (level / sum) * victim.factor * gap);
}

} // namespace cm::rewards
