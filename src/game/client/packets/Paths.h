// SPDX-License-Identifier: MIT
// What a server makes a unit do by itself: where it goes, and whether its player leads it.
//
//   SMSG_MONSTER_MOVE           packed GUID, 3.3.5a: u8 0; f32 x, y, z where it is; u32 the number of the move; u8 its kind:
//                                 0  it goes: u32 flags, u32 ms, u32 how many points after the first, f32 x, y, z the last one, then the others, packed
//                                 1  it stops there: nothing follows
//                                 4  as 0, turned by f32 (first) when it is there; one point where it is already: it turns at once
//   SMSG_CLIENT_CONTROL_UPDATE  packed GUID, u8: its client leads it, or no more
//
// A point between is packed as what it lacks to a base, by quarters of a yard, 11, 11 and 10 bits: to the last point in 1.12.1, to the middle of the first
// and of the last since 2.4.3.
//
// For who sends them:
//   - Its own client obeys a move as those of the others do. It takes the control away first: else it would go on leading it.
//   - Never to one that is rooted: its client puts it at the end of the way at once.
//   - The clients begin when they hear of it, from where they show it, and make a move that is too fast last longer: four times its speed at the most.
//   - One that stops near where they show it is put there; farther than a yard, it runs back.
//   - A client that does not know the unit loses the packet.
#pragma once

#include "game/client/packets/Units.h"

#include <cm/bytes/Expected.h>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace cm::client
{

struct UnitMove
{
    std::uint64_t guid = 0;
    PathPoint from;
    std::uint32_t id = 0;
    std::vector<PathPoint> points; // after `from`, the last one is its end; none: it stops there
    std::uint32_t ms = 0;
    std::optional<float> turned; // once it is there

    friend bool operator==(UnitMove const&, UnitMove const&) = default;
};
// It runs.
[[nodiscard]] std::vector<std::uint8_t> write_unit_move(UnitMove const& move);
[[nodiscard]] std::vector<std::uint8_t> write_client_control(std::uint64_t guid, bool allowed);

// --- The tests ---

[[nodiscard]] cm::expected<UnitMove, std::string> read_unit_move(std::span<const std::uint8_t> body); // the points between to a quarter of a yard

} // namespace cm::client
