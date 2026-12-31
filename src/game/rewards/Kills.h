// SPDX-License-Identifier: MIT
// The experience of a kill, before what the character's rest, objects and auras add.
//
// Read on official servers of 3.x, and of 2.x from level 55; elsewhere, and for all of 1.12.1, the same is taken as likely. Who has no more level to
// gain has none: that is the caller's to say.
#pragma once

#include <cm/link/Expansion.h>

#include <cstdint>
#include <optional>
#include <span>

namespace cm::rewards
{

struct Victim
{
    std::uint8_t level = 1;
    link::Expansion of = link::Expansion::classic; // the version that brought it, wherever it is
    double factor = 1; // its own: more for an elite, less for a servant
};

[[nodiscard]] bool is_gray(std::uint8_t level, std::uint8_t victim) noexcept; // too low to give anything

[[nodiscard]] std::uint32_t experience_alone(std::uint8_t level, Victim const& victim) noexcept;

// The share of one of a group: `levels`, those of all who have one, its own among them. Nothing: how much a raid of 6 to 13 has is unknown.
[[nodiscard]] std::optional<std::uint32_t> experience_in_group(std::uint8_t level, std::span<std::uint8_t const> levels, Victim const& victim) noexcept;

} // namespace cm::rewards
