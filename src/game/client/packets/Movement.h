// SPDX-License-Identifier: MIT
// A unit's movement on the wire:
//
//   MovementInfo   u32 flags (1.12.1 numbers them otherwise: move_flag), flags2 (none in 1.12.1; u8 in 2.4.3; u16 in
//                  3.3.5a), u32 time (the sender's clock, ms), f32 x, y, z, orientation;
//                  [on_transport]           its GUID (u64; 3.3.5a: packed), f32 x, y, z, orientation on it;
//                                           since 2.4.3 u32 time; 3.3.5a: u8 seat, [interpolated] u32 its time before
//                  [swimming]               f32 pitch (since 2.4.3 flying too; 3.3.5a: always_pitch too)
//                  u32 fall time;
//                  [falling]                f32 vertical speed, cos, sin, horizontal speed (the jump)
//                  [spline_elevation]       f32 elevation
//
// The client sends its own player's movement as MovementInfo alone (MSG_MOVE_*: start and stop in each direction,
// turn, pitch, jump, fall and land, swim, walk or run, facing, the heartbeat every 500 ms while moving;
// CMSG_MOVE_FALL_RESET, CMSG_MOVE_SET_FLY), which 3.3.5a's puts after the packed GUID of whom it moves (itself, or what
// it rides or controls); the server tells the others with the same opcode, the mover's packed GUID first. Read bounded,
// and what goes to the others bounded too: only the flags a client sends (flags2: only its known bits kept), every
// number finite, the position within a map, the orientation within two turns (brought into [0, 2π): the clients send some
// below 0, as a server placed them, and above 2π), the pitch within ±π/2 in 1.12.1, within a turn either way after (brought
// into [-π, π]: the keys that tilt a swimmer or a flyer stop at nothing there), the jump's speeds within ±100 yd/s and its
// direction at most a unit vector; nothing after it.
//
// What a 3.3.5a client says for itself alone is read, and taken away from what is kept: spline_enabled, in each movement it
// sends while the server moves it along a path (nothing more follows), and the three bits of its interpolations in flags2,
// one of which announces a u32.
//
// One aboard a transport tells both places: in the world, and on the transport. Whether they agree is its caller's to
// check. The one that leaves (CMSG_MOVE_CHNG_TRANSPORT, since 2.4.3) has the flag still, the GUID 0, and the world's place
// twice. 1.12.1 has no such packet: the flag comes or goes in the next movement.
//
// For who receives and tells them:
//   - A client that stands sends nothing: its silence is no sign of a lost connection.
//   - A player is never told its own movement.
//   - 2.4.3 and 1.12.1 say whom they move in no movement (their active mover); an acknowledgement has its whole GUID.
#pragma once

#include "game/client/tables/gen/Tables.h"

#include <cm/bytes/Expected.h>
#include <cm/bytes/Reader.h>

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace cm::client
{

// The flags of a MovementInfo, by the numbers of 2.4.3, which 3.3.5a kept. 1.12.1's are brought to these when read, and back
// when written (Movement.cpp): whoever holds a MovementInfo knows one set of flags.
namespace move_flag
{
inline constexpr std::uint32_t forward = 0x00000001;
inline constexpr std::uint32_t backward = 0x00000002;
inline constexpr std::uint32_t strafe_left = 0x00000004;
inline constexpr std::uint32_t strafe_right = 0x00000008;
inline constexpr std::uint32_t turn_left = 0x00000010;
inline constexpr std::uint32_t turn_right = 0x00000020;
inline constexpr std::uint32_t pitch_up = 0x00000040;
inline constexpr std::uint32_t pitch_down = 0x00000080;
inline constexpr std::uint32_t walk = 0x00000100;
inline constexpr std::uint32_t on_transport = 0x00000200;
inline constexpr std::uint32_t levitating = 0x00000400;
inline constexpr std::uint32_t root = 0x00000800;
inline constexpr std::uint32_t falling = 0x00001000;
inline constexpr std::uint32_t falling_far = 0x00002000;
inline constexpr std::uint32_t swimming = 0x00200000;
inline constexpr std::uint32_t ascending = 0x00400000;
inline constexpr std::uint32_t descending = 0x00800000;
inline constexpr std::uint32_t can_fly = 0x01000000;
inline constexpr std::uint32_t flying = 0x02000000;
inline constexpr std::uint32_t spline_elevation = 0x04000000;
inline constexpr std::uint32_t spline_enabled = 0x08000000; // on a path of the server's: sent by 3.3.5a's client alone
inline constexpr std::uint32_t water_walking = 0x10000000;
inline constexpr std::uint32_t safe_fall = 0x20000000;
inline constexpr std::uint32_t hover = 0x40000000;
// What a client may send: every bit but spline_enabled (but 3.3.5a's) and 0x80000000 (they mask them).
inline constexpr std::uint32_t from_client = 0x77FFFFFF;
// With a pitch on the wire.
inline constexpr std::uint32_t pitched = swimming | flying;
// A unit in motion: moving, turning, pitching, falling, going up or down; with none of them it stands still (what an
// observer's client checks before it sizes its delay for the unit again). 0xC010FF, as the clients have it.
inline constexpr std::uint32_t in_motion = forward | backward | strafe_left | strafe_right | turn_left | turn_right |
                                           pitch_up | pitch_down | falling | ascending | descending;
// flags2 in 2.4.3 (a u8 on the wire): the only bit known (no swimming logic; 1.12.1 has it among
// its flags); the others are dropped.
inline constexpr std::uint16_t flags2_known = 0x04;
// In 3.3.5a (a u16): two bits change what follows; kept: those the official servers told, the three of an interpolation not
// among them (0x0400, 0x0800, 0x1000: the client's own business).
inline constexpr std::uint16_t flags2_always_pitch = 0x0020;
inline constexpr std::uint16_t flags2_interpolated = 0x0400;
inline constexpr std::uint16_t flags2_known_wotlk = 0x63FB;
} // namespace move_flag

// Where a unit stands on a transport (3.3.5a: or in a vehicle's seat).
struct TransportPlace
{
    std::uint64_t guid = 0;
    float x = 0;
    float y = 0;
    float z = 0;
    float orientation = 0;
    std::uint32_t time = 0;      // since 2.4.3
    std::uint8_t seat = no_seat; // 3.3.5a
    std::uint32_t next_time = 0; // 3.3.5a, with flags2_interpolated (never kept of what is read)

    static constexpr std::uint8_t no_seat = 0xFF; // aboard, in no seat: a boat's passenger

    friend bool operator==(TransportPlace const&, TransportPlace const&) = default;
};

struct MovementInfo
{
    std::uint32_t flags = 0;
    std::uint16_t flags2 = 0;
    std::uint32_t time = 0;
    float x = 0;
    float y = 0;
    float z = 0;
    float orientation = 0;
    TransportPlace transport; // with on_transport
    float pitch = 0;          // with swimming or flying (3.3.5a: or flags2_always_pitch)
    std::uint32_t fall_time = 0;
    // The jump, with falling: vertical speed (negative: up), direction, horizontal speed.
    float jump_vz = 0;
    float jump_cos = 0;
    float jump_sin = 0;
    float jump_xy_speed = 0;
    float spline_elevation = 0; // with spline_elevation

    friend bool operator==(MovementInfo const&, MovementInfo const&) = default;
};

// The edge of a map: 32 tiles of 533⅓ yards on each side of its centre (no position of the game is beyond).
inline constexpr float max_coordinate = 17066.666f;
// The most a jump's or a fall's speed may be, in yd/s (a fall's end speed is 60.1; a mount runs at 14, an epic flight
// at 21.7).
inline constexpr float max_jump_speed = 100.0f;

struct Moved
{
    std::uint64_t guid = 0;
    MovementInfo movement;
};

// A MovementInfo at the reader's position, for the process's version, checked (above); the reader stops after it.
[[nodiscard]] cm::expected<MovementInfo, std::string> read_movement_info(bytes::Reader& r);
// What a client sends of a movement, nothing after it: whom it moves (0 before 3.3.5a: its own player), and how.
[[nodiscard]] cm::expected<Moved, std::string> read_client_movement(std::span<const std::uint8_t> body);
// The same without whom it moves: 3.3.5a's caller has to check it is its player (read_client_movement).
[[nodiscard]] cm::expected<MovementInfo, std::string> read_movement(std::span<const std::uint8_t> body);
// The same, written as the client sends it (the tests); `guid`: 3.3.5a's.
[[nodiscard]] std::vector<std::uint8_t> write_movement(MovementInfo const& movement, std::uint64_t guid = 0);

// MovementInfo for the version E, appended to `out`; always true.
template <link::Expansion E>
bool write_movement_info(std::vector<std::uint8_t>& out, MovementInfo const& movement);
// The same for the process's version (the tests).
void write_movement_info(std::vector<std::uint8_t>& out, MovementInfo const& movement);
// What the others are told of a unit's movement (MSG_MOVE_* from the server): its packed GUID, then its MovementInfo.
template <link::Expansion E>
bool write_moved(std::vector<std::uint8_t>& out, std::uint64_t guid, MovementInfo const& movement);

// What a test reads back of a MSG_MOVE_* from the server.
[[nodiscard]] cm::expected<Moved, std::string> read_moved(std::span<const std::uint8_t> body);

// The movement opcodes a client sends with a MovementInfo alone (some are not in 1.12.1); `relayed`: told to those who see it
// (no client reads CMSG_MOVE_FALL_RESET, CMSG_MOVE_SET_FLY nor CMSG_MOVE_CHNG_TRANSPORT).
struct MoveOpcode
{
    Opcode opcode;
    bool relayed = true;
};
[[nodiscard]] std::span<const MoveOpcode> move_opcodes() noexcept;

// CMSG_MOVE_TIME_SKIPPED: the client's
// own player (u64 GUID; 3.3.5a: packed) and the ms it did not simulate (a frame past 250 ms: the rest; its movements'
// times keep its real clock). Its others are told MSG_MOVE_TIME_SKIPPED, its packed GUID then the same ms, in the three
// versions: their client moves that unit's time anchor by the ms, so it does not play again the time it did not move.
// It comes from a client that stands too, and at each frame while the model of its transport loads: not a flood.
struct TimeSkipped
{
    std::uint64_t guid = 0;
    std::uint32_t ms = 0;
};
// The client's, for the process's version; nothing after it.
[[nodiscard]] cm::expected<TimeSkipped, std::string> read_time_skipped(std::span<const std::uint8_t> body);
// The same, written as the client sends it (the tests).
[[nodiscard]] std::vector<std::uint8_t> write_time_skipped(TimeSkipped const& skipped);
// What the others are told, appended to `out`; read back by the tests.
void write_time_skipped_told(std::vector<std::uint8_t>& out, TimeSkipped const& skipped);
[[nodiscard]] cm::expected<TimeSkipped, std::string> read_time_skipped_told(std::span<const std::uint8_t> body);

} // namespace cm::client
