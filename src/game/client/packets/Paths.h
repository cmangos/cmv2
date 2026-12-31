// SPDX-License-Identifier: MIT
// A unit that the server moves along a path: a creature that walks, a player on a taxi, one that flees or charges. As the official servers
// wrote it, in the three versions.
//
//   SMSG_MONSTER_MOVE             packed GUID; 3.3.5a: u8 0x40 when it leaves a vehicle by its own will, else 0
//   SMSG_MONSTER_MOVE_TRANSPORT   packed GUID, the packed GUID of what carries it, 3.3.5a: u8 its seat (0xFF: none), and that u8; its places are
//                                 then on what carries it
//     f32 x, y, z   where it is
//     u32 its number: any, another for each move
//     u8 how it ends: 0 as the path leads, 1 at once: nothing follows, 2 it faces a point (3 x f32), 3 a unit (u64 GUID), 4 an angle (f32)
//     u32 path flags           1.12.1 and 2.4.3   3.3.5a
//           running            0x100              0x1000    without it 1.12.1 and 2.4.3 put the unit at a walk, and leave it so
//           flying             0x200              0x2000    a smooth curve
//           falling            0x2                0x200
//           goes round         0x100000           0x180000  (0x100000 there: its first round, that begins elsewhere)
//           jumping            -                  0x800
//           keeps its facing   -                  0x4000
//           a stance           -                  0x200000
//     3.3.5a, with a stance: u8 which, u32 when, in ms; u32 how long it takes, ms; 3.3.5a, jumping: f32 its fall, u32 when, in ms
//     u32 how many points
//     flying: the points, 3 x f32 each. Else: the last one, 3 x f32, then the others, u32 each: how far they are, in quarters of a yard, x in 11 bits,
//     y in 11, z in 10, before the last one (1.12.1) or before the middle between where it is and the last one (since 2.4.3)
//
//   The same path in the block that creates the unit, for who sees it only then: Units.h, Update.h; write_path here
//
//   SMSG_CLIENT_CONTROL_UPDATE   packed GUID, u8: its client may move it (1), or the server alone (0)
//   CMSG_MOVE_SPLINE_DONE        its client says that the unit it moves is at the end: its movement (3.3.5a: its packed GUID before), u32 the number of
//                                the path, 1.12.1: f32 how much of it was done
//
// For who sends them:
//   - To who has the unit already, or it is lost. On what carries it, after it too.
//   - The client begins when it reads it, from where it draws the unit. No packet says "already begun": who comes later is told in the creation.
//   - The client goes no faster than 28 yd/s or four times its run (flying: 50; 1.12.1: ten times its run): it then comes later than said. 0 ms: that
//     fast. Give the real time (movement/Curve.h).
//   - A rooted unit does not go: its client puts it at the end at once.
//   - SMSG_MONSTER_MOVE takes a passenger off what carries it.
//   - A new path takes the place of the one before, whose end is then never said. The end is said for the unit a client moves, and not always: never wait
//     for it.
//   - It stands up who sits.
//   - Take its commands from a player before its path, or its client goes on believing it moves.
#pragma once

#include "game/client/packets/Movement.h"
#include "game/movement/Point.h"

#include <cm/bytes/Expected.h>
#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>
#include <cm/link/Expansion.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace cm::client
{

using PathPoint = movement::Point;

enum class PathFacing : std::uint8_t
{
    none, // where the path leads
    angle,
    target,
    point
};

// A path under way, as the block that creates a unit says it.
struct UnitPath
{
    std::uint32_t id = 0;
    std::uint32_t passed_ms = 0; // how long ago it left
    std::uint32_t duration_ms = 0;
    bool running = false;
    bool flying = false;   // a smooth curve
    bool cyclic = false;   // and starts again: it has no end
    bool entering = false; // 3.3.5a: in its first round, that begins elsewhere
    PathFacing facing = PathFacing::none;
    float angle = 0;
    std::uint64_t target = 0;
    PathPoint point;
    // Every point the client's curve needs: one before the first and one after the last too.
    std::vector<PathPoint> points;
    PathPoint end;

    friend bool operator==(UnitPath const&, UnitPath const&) = default;
};

// The most points a path is written or read with.
inline constexpr std::uint32_t max_path_points = 1000;

struct PathJump
{
    float fall = 0; // how much faster it falls each second, in yd/s
    std::uint32_t start_ms = 0;

    friend bool operator==(PathJump const&, PathJump const&) = default;
};
struct PathStance
{
    std::uint8_t which = 0; // 0 on the ground, 2 in flight, 3 hovering
    std::uint32_t start_ms = 0;

    friend bool operator==(PathStance const&, PathStance const&) = default;
};

struct UnitMove
{
    std::uint64_t guid = 0;
    PathPoint from;
    std::uint32_t id = 0;
    std::vector<PathPoint> points; // after `from`, the last one is its end; none: it stops there, and nothing below counts
    std::uint32_t ms = 0;
    std::optional<float> turned; // once it is there: to this angle; or to this unit, or to this point. One of the three at most
    std::optional<std::uint64_t> faces = std::nullopt;
    std::optional<PathPoint> looks_at = std::nullopt;
    bool walks = false;  // else it runs
    bool flying = false; // a smooth curve
    bool cyclic = false; // from its last point to its first, and so on
    bool falling = false;
    bool keeps_facing = false;                      // 3.3.5a
    std::optional<PathJump> jump = std::nullopt;     // 3.3.5a
    std::optional<PathStance> stance = std::nullopt; // 3.3.5a
    std::uint64_t transport = 0;                     // aboard: its places are on it
    std::uint8_t seat = TransportPlace::no_seat;     // 3.3.5a
    bool leaves_vehicle = false;                     // 3.3.5a

    friend bool operator==(UnitMove const&, UnitMove const&) = default;
};

[[nodiscard]] constexpr Opcode opcode_of(UnitMove const& move) noexcept
{
    return move.transport != 0 ? Opcode::SMSG_MONSTER_MOVE_TRANSPORT : Opcode::SMSG_MONSTER_MOVE;
}
// Of max_path_points at most. Not flying, a point between that is too far to be said (256 yards, 128 in height) is left out: it goes straight past it.
[[nodiscard]] std::vector<std::uint8_t> write_unit_move(UnitMove const& move);
[[nodiscard]] cm::expected<UnitMove, std::string> read_unit_move(std::span<const std::uint8_t> body, bool aboard = false); // the tests; to a quarter of a yard

// The same path, `passed_ms` after it began, for who sees the unit from now on. `orientation`: how it stood when it left. Not of one that stops.
[[nodiscard]] UnitPath under_way(UnitMove const& move, float orientation, std::uint32_t passed_ms);

// In the block that creates a unit, after its speeds: u32 path flags, what it will face (an angle f32, a GUID u64, a point 3 x f32, or nothing), u32 ms
// passed, u32 ms in all, u32 its number; 3.3.5a: f32 1, f32 1, f32 0, u32 0 (no jump); u32 count, the points; 3.3.5a: u8 1 when flown; its end.
// The client goes along it only when the unit's movement says spline_enabled and forward.
template <link::Expansion E>
void write_path(bytes::Writer& w, UnitPath const& path);
[[nodiscard]] cm::expected<UnitPath, std::string> read_path(bytes::Reader& r); // the tests

[[nodiscard]] std::vector<std::uint8_t> write_client_control(std::uint64_t guid, bool allowed);
struct ClientControl
{
    std::uint64_t guid = 0;
    bool allowed = false;
};
[[nodiscard]] cm::expected<ClientControl, std::string> read_client_control(std::span<const std::uint8_t> body); // the tests

struct PathDone
{
    std::uint64_t guid = 0; // 3.3.5a
    MovementInfo movement;
    std::uint32_t id = 0;
    float progress = 1; // 1.12.1
};
[[nodiscard]] cm::expected<PathDone, std::string> read_path_done(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_path_done(PathDone const& done); // the tests

} // namespace cm::client
