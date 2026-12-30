// SPDX-License-Identifier: MIT
#include "game/talents/Rules.h"

#include <algorithm>
#include <numeric>

namespace cm::talents
{

namespace
{

constexpr std::uint32_t gold = 10'000; // copper

Rank const* find(std::span<const Rank> learned, std::uint32_t talent) noexcept
{
    auto const at = std::ranges::find(learned, talent, &Rank::talent);
    return at == learned.end() ? nullptr : &*at;
}

} // namespace

std::uint32_t points_at(std::uint8_t level) noexcept
{
    constexpr std::uint8_t last_without = 9;
    return level <= last_without ? 0 : level - last_without;
}

std::uint32_t spent(std::span<const Rank> learned) noexcept
{
    return std::accumulate(learned.begin(), learned.end(), 0U, [](std::uint32_t sum, Rank const& one) { return sum + one.rank + 1U; });
}

Refusal check(Data const& data, std::uint8_t class_id, std::span<const Rank> learned, std::uint32_t points, Rank const& wanted,
    std::function<bool(std::uint32_t)> const& knows)
{
    auto const* const talent = data.talents.find(wanted.talent);
    if (talent == nullptr || !data.is_for(*talent, class_id))
        return Refusal::no_such_talent;
    if (wanted.rank >= talent->ranks())
        return Refusal::no_such_rank;
    auto const* const has = find(learned, wanted.talent);
    if (has != nullptr && has->rank >= wanted.rank)
        return Refusal::known_already;
    auto const cost = wanted.rank + 1U - (has == nullptr ? 0U : has->rank + 1U);
    auto const used = spent(learned);
    if (used > points || points - used < cost)
        return Refusal::not_enough_points;
    for (std::size_t i = 0; i < talent->needs.size(); ++i)
    {
        // The client still names two that are gone from its own trees: nobody was ever asked for them.
        if (talent->needs.at(i) == 0 || data.talents.find(talent->needs.at(i)) == nullptr)
            continue;
        if (auto const* const other = find(learned, talent->needs.at(i)); other == nullptr || other->rank < talent->needs_rank.at(i))
            return Refusal::needs_another;
    }
    std::uint32_t above = 0;
    for (auto const& one : learned)
        if (auto const* const other = data.talents.find(one.talent); other != nullptr && other->tree == talent->tree && other->tier < talent->tier)
            above += one.rank + 1U;
    if (above < talent->tier * points_a_tier)
        return Refusal::tree_too_small;
    if (talent->needs_spell != 0 && !knows(talent->needs_spell))
        return Refusal::needs_a_spell;
    return Refusal::none;
}

std::uint32_t forget_price(std::uint32_t last, std::uint32_t months) noexcept
{
    constexpr std::uint32_t step = 5 * gold;
    constexpr std::uint32_t least = 10 * gold; // once it cost that
    constexpr std::uint32_t most = 50 * gold;
    if (last == 0)
        return gold;
    if (last < step)
        return step;
    if (last < least)
        return least;
    if (months == 0)
        return std::min(last, most - step) + step;
    auto const less = std::uint64_t{months} * step;
    return less >= last - least ? least : last - static_cast<std::uint32_t>(less);
}

std::uint32_t open_sockets(std::uint8_t level) noexcept
{
    struct Opens
    {
        std::uint8_t level = 0;
        std::uint32_t sockets = 0;
    };
    constexpr std::array all{Opens{15, 0b000011}, Opens{30, 0b001000}, Opens{50, 0b000100}, Opens{70, 0b010000}, Opens{80, 0b100000}};
    std::uint32_t out = 0;
    for (auto const& one : all)
        if (level >= one.level)
            out |= one.sockets;
    return out;
}

} // namespace cm::talents
