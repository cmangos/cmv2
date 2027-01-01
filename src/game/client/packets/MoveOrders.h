// SPDX-License-Identifier: MIT
// The server's orders to a client about its own unit's movement, and its acknowledgements. An order has a counter, one count for
// every kind of order, from 0 at each entry into the world; the client queues it, obeys it when it simulates it (a root
// in the air: once it landed), then acknowledges it with that counter and its movement at that moment:
//
//   SMSG_FORCE_MOVE_ROOT, SMSG_FORCE_MOVE_UNROOT          packed GUID, u32 counter
//   CMSG_FORCE_MOVE_ROOT_ACK, CMSG_FORCE_MOVE_UNROOT_ACK  u64 GUID (3.3.5a: packed), u32 counter, MovementInfo
//
//   SMSG_MOVE_WATER_WALK, SMSG_MOVE_LAND_WALK             likewise, and the two pairs below
//   SMSG_MOVE_FEATHER_FALL, SMSG_MOVE_NORMAL_FALL
//   SMSG_MOVE_SET_HOVER, SMSG_MOVE_UNSET_HOVER
//   CMSG_MOVE_WATER_WALK_ACK, CMSG_MOVE_FEATHER_FALL_ACK, CMSG_MOVE_HOVER_ACK    as the others, then f32: 1 it is so, 0 it is not any more
//
// The others are told MSG_MOVE_WATER_WALK, MSG_MOVE_FEATHER_FALL, MSG_MOVE_HOVER, both ways; MSG_MOVE_ROOT or MSG_MOVE_UNROOT, as a movement (write_moved, Movement.h).
//
// For who sends them:
//   - Never an acknowledgement: of an order about a unit the client does not know; in 1.12.1, of a push given to one that is
//     rooted. A late one: while the model of its transport loads. None is a reason to close the connection.
//   - SMSG_FORCE_RUN_SPEED_CHANGE (not written here) has a byte before its speed since 2.4.3, not in 1.12.1.
//
// A place given at once, on the same map (a chair), with the same count:
//   MSG_MOVE_TELEPORT_ACK    to it: packed GUID, u32 counter, MovementInfo (the place; no motion)
//   MSG_MOVE_TELEPORT_ACK    its answer, once it stands there: u64 GUID (3.3.5a: packed), u32 counter, u32 its time
// The others are told MSG_MOVE_TELEPORT, as a movement. 1.12.1 and 2.4.3 only take the place in the world, and leave the
// transport they are on.
//
//   SMSG_STANDSTATE_UPDATE   u8 stand state: the client's own unit sits or stands
//   SMSG_STANDSTATE_CHANGE_FAILURE_OBSOLETE   1.12.1: empty: back to the stand state of its fields
//
// The client sits or stands before it asks (CMSG_STANDSTATECHANGE, Chat.h): a refusal is always answered
// (stand_state_refused), else it stays so for itself alone, and 1.12.1's asks again at each frame.
#pragma once

#include "game/client/packets/Movement.h"

#include <cm/bytes/Expected.h>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace cm::client
{

struct MoveOrder
{
    std::uint64_t guid = 0;
    std::uint32_t counter = 0;
};

// The body of SMSG_FORCE_MOVE_ROOT and SMSG_FORCE_MOVE_UNROOT; read back by the tests.
[[nodiscard]] std::vector<std::uint8_t> write_move_order(MoveOrder const& order);
[[nodiscard]] cm::expected<MoveOrder, std::string> read_move_order(std::span<const std::uint8_t> body);

struct MoveOrderAck
{
    std::uint64_t guid = 0;
    std::uint32_t counter = 0;
    // None: not one this version reads, or refused (Movement.h's bounds). The order is acknowledged all the same,
    // its movement not taken.
    std::optional<MovementInfo> movement;
};

// CMSG_FORCE_MOVE_ROOT_ACK's and CMSG_FORCE_MOVE_UNROOT_ACK's, for the process's version.
[[nodiscard]] cm::expected<MoveOrderAck, std::string> read_move_order_ack(std::span<const std::uint8_t> body);
// CMSG_MOVE_WATER_WALK_ACK's, CMSG_MOVE_FEATHER_FALL_ACK's, CMSG_MOVE_HOVER_ACK's: what it says of it is in the flags of its movement too.
[[nodiscard]] cm::expected<MoveOrderAck, std::string> read_move_mode_ack(std::span<const std::uint8_t> body);
// The same, written as the client sends it (the tests).
[[nodiscard]] std::vector<std::uint8_t> write_move_order_ack(MoveOrderAck const& ack);

[[nodiscard]] std::vector<std::uint8_t> write_teleport(MoveOrder const& order, MovementInfo const& to);
struct Teleport
{
    MoveOrder order;
    MovementInfo to;
};
[[nodiscard]] cm::expected<Teleport, std::string> read_teleport(std::span<const std::uint8_t> body); // the tests
[[nodiscard]] cm::expected<MoveOrder, std::string> read_teleport_ack(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_teleport_ack(MoveOrder const& order, std::uint32_t time); // the tests

[[nodiscard]] std::vector<std::uint8_t> write_stand_state_update(std::uint8_t state);
// What tells a client that it may not sit or stand up as it did: its opcode and its body, with the state it really has.
struct StandStateRefusal
{
    Opcode opcode;
    std::vector<std::uint8_t> body;
};
[[nodiscard]] StandStateRefusal stand_state_refused(std::uint8_t state);

} // namespace cm::client
