// SPDX-License-Identifier: MIT
// How fast a player goes. Its own client is ordered, as for any order about its movement (MoveOrders.h: the same count), and says when it
// goes so; the others are told as of a movement:
//
//   SMSG_FORCE_RUN_SPEED_CHANGE...      packed GUID, u32 counter, since 2.4.3 and for the run alone u8 1, f32 yards a second
//   CMSG_FORCE_RUN_SPEED_CHANGE_ACK...  u64 GUID (3.3.5a: packed), u32 counter, MovementInfo, f32 the speed
//   MSG_MOVE_SET_RUN_SPEED...           packed GUID, MovementInfo, f32
//
// Who comes later learns the speeds with the creation of the player (Update.h). 1.12.1 has none for the flight.
#pragma once

#include "game/client/packets/Movement.h"
#include "game/client/packets/MoveOrders.h"

#include <cm/bytes/Expected.h>

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace cm::client
{

enum class Pace : std::uint8_t // its place in Movement::speeds
{
    walk,
    run,
    run_back,
    swim,
    swim_back,
    flight,
    flight_back,
};
struct PaceOpcodes
{
    Pace pace{};
    Opcode order{};
    Opcode ack{};
    Opcode told{};
};
inline constexpr std::array pace_opcodes{
    PaceOpcodes{Pace::walk, Opcode::SMSG_FORCE_WALK_SPEED_CHANGE, Opcode::CMSG_FORCE_WALK_SPEED_CHANGE_ACK, Opcode::MSG_MOVE_SET_WALK_SPEED},
    PaceOpcodes{Pace::run, Opcode::SMSG_FORCE_RUN_SPEED_CHANGE, Opcode::CMSG_FORCE_RUN_SPEED_CHANGE_ACK, Opcode::MSG_MOVE_SET_RUN_SPEED},
    PaceOpcodes{
        Pace::run_back, Opcode::SMSG_FORCE_RUN_BACK_SPEED_CHANGE, Opcode::CMSG_FORCE_RUN_BACK_SPEED_CHANGE_ACK, Opcode::MSG_MOVE_SET_RUN_BACK_SPEED},
    PaceOpcodes{Pace::swim, Opcode::SMSG_FORCE_SWIM_SPEED_CHANGE, Opcode::CMSG_FORCE_SWIM_SPEED_CHANGE_ACK, Opcode::MSG_MOVE_SET_SWIM_SPEED},
    PaceOpcodes{
        Pace::swim_back, Opcode::SMSG_FORCE_SWIM_BACK_SPEED_CHANGE, Opcode::CMSG_FORCE_SWIM_BACK_SPEED_CHANGE_ACK, Opcode::MSG_MOVE_SET_SWIM_BACK_SPEED},
    PaceOpcodes{Pace::flight, Opcode::SMSG_FORCE_FLIGHT_SPEED_CHANGE, Opcode::CMSG_FORCE_FLIGHT_SPEED_CHANGE_ACK, Opcode::MSG_MOVE_SET_FLIGHT_SPEED},
    PaceOpcodes{Pace::flight_back, Opcode::SMSG_FORCE_FLIGHT_BACK_SPEED_CHANGE, Opcode::CMSG_FORCE_FLIGHT_BACK_SPEED_CHANGE_ACK,
        Opcode::MSG_MOVE_SET_FLIGHT_BACK_SPEED},
};

struct PaceOrder
{
    MoveOrder order;
    float speed = 0;
};
[[nodiscard]] std::vector<std::uint8_t> write_pace_order(Pace pace, PaceOrder const& order);
[[nodiscard]] cm::expected<PaceOrder, std::string> read_pace_order(Pace pace, std::span<const std::uint8_t> body); // the tests
struct PaceAck
{
    MoveOrder order;
    MovementInfo movement;
    float speed = 0;
};
[[nodiscard]] cm::expected<PaceAck, std::string> read_pace_ack(std::span<const std::uint8_t> body);
[[nodiscard]] std::vector<std::uint8_t> write_pace_ack(PaceAck const& ack); // the tests
[[nodiscard]] std::vector<std::uint8_t> write_pace_told(std::uint64_t guid, MovementInfo const& movement, float speed);

} // namespace cm::client
