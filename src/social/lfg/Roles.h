// SPDX-License-Identifier: MIT
// The roles of the dungeon finder, and how those who would play are shared out among them: one tank, one healer, three for the damage.
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace cm::social
{

// The client's bits.
namespace dungeon_role
{
inline constexpr std::uint8_t leader = 0x01; // it would lead
inline constexpr std::uint8_t tank = 0x02;
inline constexpr std::uint8_t healer = 0x04;
inline constexpr std::uint8_t damage = 0x08;
inline constexpr std::uint8_t fight = tank | healer | damage;
inline constexpr std::uint8_t all = leader | fight;
} // namespace dungeon_role

inline constexpr std::size_t dungeon_party = 5;

// What a class can be, the lead too. 0: no such class.
[[nodiscard]] std::uint8_t roles_of_class(std::uint8_t class_id) noexcept;

// Who is still looked for.
struct RoleNeeds
{
    std::uint8_t tanks = 1;
    std::uint8_t healers = 1;
    std::uint8_t damage = 3;
    friend bool operator==(RoleNeeds const&, RoleNeeds const&) = default;
};

// Gives each of these its one role among those it would play. False: they cannot be of one party. The rarest first: who would tank or
// deal damage tanks, when nobody else does.
[[nodiscard]] bool share_out(std::span<const std::uint8_t> would_play, std::span<std::uint8_t> role) noexcept;
[[nodiscard]] RoleNeeds needs_of(std::span<const std::uint8_t> role) noexcept;

} // namespace cm::social
