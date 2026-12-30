// SPDX-License-Identifier: MIT
// How many points a character has for its talents, what it may learn with them, what it costs to forget them, which sockets are open for its
// glyphs. The client checks nothing of it: it sends any next rank of any talent of its class. Numbers in, an answer out.
//
// Read on some 4,200 entries of official characters of 3.x, and on 357 different trees of 3.3: they follow these rules, all but a dozen that were
// changing.
#pragma once

#include "game/talents/Tree.h"

#include <functional>
#include <span>

namespace cm::talents
{

inline constexpr std::uint32_t points_a_tier = 5;
inline constexpr std::uint8_t most_specs = 2; // sets of talents; since 3.3.5a, one before
inline constexpr std::uint32_t both_specs_level = 40; // from which it knows the spells that go from one to the other

// All it has at this level, spent or not: one a level from the tenth.
[[nodiscard]] std::uint32_t points_at(std::uint8_t level) noexcept;
[[nodiscard]] std::uint32_t spent(std::span<const Rank> learned) noexcept;

enum class Refusal : std::uint8_t
{
    none,
    no_such_talent, // for its class
    no_such_rank,
    known_already,
    not_enough_points,
    tree_too_small, // too few points in the tiers above it
    needs_another,
    needs_a_spell,
};
// `learned`: one of each talent at most. A rank may be wanted without those before it: it costs them all.
[[nodiscard]] Refusal check(Data const& data, std::uint8_t class_id, std::span<const Rank> learned, std::uint32_t points, Rank const& wanted,
    std::function<bool(std::uint32_t spell)> const& knows);

// Copper. `last`: what it cost the last time, 0: it never forgot them; `months` that went by since, whole.
[[nodiscard]] std::uint32_t forget_price(std::uint32_t last, std::uint32_t months) noexcept;

// The sockets open at this level, a bit each.
[[nodiscard]] std::uint32_t open_sockets(std::uint8_t level) noexcept;

} // namespace cm::talents
