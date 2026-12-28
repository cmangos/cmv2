// SPDX-License-Identifier: MIT
// What the blocks and the movements of units have in common on the wire, by version (private to these packets): the
// numbers of the movement flags, whether a pitch follows, the speeds told.
#pragma once

#include "game/client/packets/Movement.h"

#include <cm/bytes/Writer.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace cm::client
{

inline void append(std::vector<std::uint8_t>& out, bytes::Writer const& w)
{
    auto const view = w.view();
    out.insert(out.end(), view.begin(), view.end());
}

// 1.12.1's flags and ours: the same up to walk and from water_walking on, swimming and spline_elevation too; the others
// moved. From levitating to the last start it holds back until it lands, each is one bit higher; it has no pending root, no
// ascent and no descent. Its 0x800000 and 0x1000000 (can fly, flying) carry no pitch.
inline constexpr std::uint32_t classic_same = 0x742001FF;
inline constexpr std::uint32_t classic_one_higher = 0x001FF800;
inline constexpr std::uint32_t classic_one_lower = 0x01800000;
inline constexpr std::uint32_t classic_spline_enabled = 0x00400000;
inline constexpr std::uint32_t classic_on_transport = 0x02000000;
inline constexpr std::uint32_t classic_no_swim_logic = 0x00000400; // ours: in flags2

[[nodiscard]] constexpr std::uint32_t of_classic(std::uint32_t flags) noexcept
{
    return (flags & classic_same) | ((flags & classic_one_higher) >> 1) | ((flags & classic_one_lower) << 1) |
           ((flags & classic_spline_enabled) != 0 ? move_flag::spline_enabled : 0) |
           ((flags & classic_on_transport) != 0 ? move_flag::on_transport : 0);
}

[[nodiscard]] constexpr std::uint32_t to_classic(std::uint32_t flags) noexcept
{
    return (flags & classic_same) | ((flags << 1) & classic_one_higher) | ((flags >> 1) & classic_one_lower) |
           ((flags & move_flag::spline_enabled) != 0 ? classic_spline_enabled : 0) |
           ((flags & move_flag::on_transport) != 0 ? classic_on_transport : 0);
}
static_assert(of_classic(0x2000) == move_flag::falling && of_classic(0x1000) == move_flag::root);
static_assert(to_classic(move_flag::can_fly | move_flag::flying) == 0x01800000);

// Our flags at the numbers of the version.
[[nodiscard]] constexpr std::uint32_t to_wire(Expansion expansion, std::uint32_t flags) noexcept
{
    return expansion < Expansion::tbc ? to_classic(flags) : flags;
}

// A pitch follows (our flags).
[[nodiscard]] constexpr bool pitched(Expansion expansion, std::uint32_t flags, std::uint16_t flags2) noexcept
{
    if (expansion < Expansion::tbc)
        return (flags & move_flag::swimming) != 0;
    return (flags & move_flag::pitched) != 0 ||
           (expansion >= Expansion::wotlk && (flags2 & move_flag::flags2_always_pitch) != 0);
}

// The speeds the version is told, in order, among: walk, run, run back, swim, swim back, flight, flight back, turn,
// pitch. No flight in 1.12.1, a pitch in 3.3.5a alone.
inline constexpr std::array<std::uint8_t, 6> speeds_classic{0, 1, 2, 3, 4, 7};
inline constexpr std::array<std::uint8_t, 9> speeds_all{0, 1, 2, 3, 4, 5, 6, 7, 8};
[[nodiscard]] constexpr std::span<const std::uint8_t> speeds_told(Expansion expansion) noexcept
{
    if (expansion < Expansion::tbc)
        return speeds_classic;
    return std::span{speeds_all}.first(expansion < Expansion::wotlk ? 8 : 9);
}

} // namespace cm::client
