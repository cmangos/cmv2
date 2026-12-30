// SPDX-License-Identifier: MIT
// The rules of the game that a server may want otherwise, a number each: their names, what they are worth in the original game, between what
// they may go. Who plays by them (the maps) reads one value, the final one: whether somebody changed it, it does not know.
//
// To add one: a line here, and `rules.of(Rule::...)` where it is used. A number that the clients impose is no rule: it stays in the code.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace cm::rules
{

enum class Rule : std::uint8_t
{
    duel_countdown,
    duel_leave_distance,
    duel_return_distance,
    duel_return_time,
    duel_answer_time,
};

struct RuleDef
{
    Rule rule{};
    std::string_view name;
    double original = 0;
    double min = 0;
    double max = 0;
    std::string_view unit;
    std::string_view description;
};

inline constexpr std::array<RuleDef, 5> all{{
    {Rule::duel_countdown, "duel.countdown", 3, 1, 60, "seconds", "Between the moment a duel is accepted and its beginning"}, // below 1, the clients count for ever
    {Rule::duel_leave_distance, "duel.leave_distance", 50, 5, 500, "yards", "Who goes farther than this from the flag of its duel is told to come back"},
    {Rule::duel_return_distance, "duel.return_distance", 40, 5, 500, "yards", "How near the flag it must come back"},
    {Rule::duel_return_time, "duel.return_time", 10, 1, 600, "seconds", "How long it has for that, before it has lost (its client always shows 10)"},
    {Rule::duel_answer_time, "duel.answer_time", 65, 5, 600, "seconds", "A duel nobody answers is called off after this (the clients refuse by themselves after 60)"},
}};

[[nodiscard]] constexpr bool in_order() noexcept
{
    for (std::size_t i = 0; i < all.size(); ++i)
        if (static_cast<std::size_t>(all[i].rule) != i || all[i].original < all[i].min || all[i].original > all[i].max)
            return false;
    return true;
}
static_assert(in_order(), "the rules go in the order of their enumeration, each within its bounds");

[[nodiscard]] constexpr RuleDef const* find_rule(std::string_view name) noexcept
{
    for (auto const& one : all)
        if (one.name == name)
            return &one;
    return nullptr;
}

class Rules // the final values
{
public:
    constexpr Rules() noexcept // the original game
    {
        for (std::size_t i = 0; i < all.size(); ++i)
            m_values[i] = all[i].original;
    }
    [[nodiscard]] constexpr double of(Rule rule) const noexcept { return m_values[static_cast<std::size_t>(rule)]; }
    // Outside of its bounds: false, and nothing changes.
    constexpr bool set(Rule rule, double value) noexcept
    {
        auto const& def = all[static_cast<std::size_t>(rule)];
        if (!(value >= def.min && value <= def.max))
            return false;
        m_values[static_cast<std::size_t>(rule)] = value;
        return true;
    }
    friend bool operator==(Rules const&, Rules const&) = default;

private:
    std::array<double, all.size()> m_values{};
};

} // namespace cm::rules
