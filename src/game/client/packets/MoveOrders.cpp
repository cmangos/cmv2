// SPDX-License-Identifier: MIT
#include "game/client/packets/MoveOrders.h"

#include "game/client/packets/Update.h"

#include <cm/bytes/Reader.h>
#include <cm/bytes/Writer.h>

namespace cm::client
{

namespace
{

void append_u32(std::vector<std::uint8_t>& out, std::uint32_t value)
{
    for (int shift = 0; shift < 32; shift += 8)
        out.push_back(static_cast<std::uint8_t>(value >> shift));
}

} // namespace

std::vector<std::uint8_t> write_move_order(MoveOrder const& order)
{
    std::vector<std::uint8_t> out;
    write_packed_guid(out, order.guid);
    append_u32(out, order.counter);
    return out;
}

cm::expected<MoveOrder, std::string> read_move_order(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    MoveOrder order;
    order.guid = read_packed_guid(r);
    order.counter = r.u32();
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"a movement order: not a packed GUID and a counter"});
    return order;
}

cm::expected<MoveOrderAck, std::string> read_move_order_ack(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    MoveOrderAck ack;
    ack.guid = since(Expansion::wotlk) ? read_packed_guid(r) : r.u64();
    ack.counter = r.u32();
    if (!r.ok())
        return cm::unexpected(std::string{"a movement order's acknowledgement: cut short"});
    if (auto const movement = read_movement_info(r); movement && r.at_end())
        ack.movement = *movement;
    return ack;
}

cm::expected<MoveOrderAck, std::string> read_move_mode_ack(std::span<const std::uint8_t> body)
{
    constexpr std::size_t of_the_word = 4;
    if (body.size() < of_the_word)
        return cm::unexpected(std::string{"the acknowledgement of a way to move: cut short"});
    return read_move_order_ack(body.first(body.size() - of_the_word));
}

std::vector<std::uint8_t> write_move_order_ack(MoveOrderAck const& ack)
{
    std::vector<std::uint8_t> out;
    if (since(Expansion::wotlk))
        write_packed_guid(out, ack.guid);
    else
        for (int shift = 0; shift < 64; shift += 8)
            out.push_back(static_cast<std::uint8_t>(ack.guid >> shift));
    append_u32(out, ack.counter);
    if (ack.movement)
        write_movement_info(out, *ack.movement);
    return out;
}

std::vector<std::uint8_t> write_teleport(MoveOrder const& order, MovementInfo const& to)
{
    auto out = write_move_order(order);
    write_movement_info(out, to);
    return out;
}

cm::expected<Teleport, std::string> read_teleport(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    Teleport out;
    out.order.guid = read_packed_guid(r);
    out.order.counter = r.u32();
    if (!r.ok())
        return cm::unexpected(std::string{"MSG_MOVE_TELEPORT_ACK: cut short"});
    auto const to = read_movement_info(r);
    if (!to)
        return cm::unexpected(to.error());
    if (!r.at_end())
        return cm::unexpected(std::string{"MSG_MOVE_TELEPORT_ACK: bytes after it"});
    out.to = *to;
    return out;
}

cm::expected<MoveOrder, std::string> read_teleport_ack(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    MoveOrder order;
    order.guid = since(Expansion::wotlk) ? read_packed_guid(r) : r.u64();
    order.counter = r.u32();
    r.u32(); // its time
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"MSG_MOVE_TELEPORT_ACK: not a GUID, a counter and a time"});
    return order;
}

std::vector<std::uint8_t> write_teleport_ack(MoveOrder const& order, std::uint32_t time)
{
    std::vector<std::uint8_t> out;
    if (since(Expansion::wotlk))
        write_packed_guid(out, order.guid);
    else
        for (int shift = 0; shift < 64; shift += 8)
            out.push_back(static_cast<std::uint8_t>(order.guid >> shift));
    append_u32(out, order.counter);
    append_u32(out, time);
    return out;
}

std::vector<std::uint8_t> write_stand_state_update(std::uint8_t state)
{
    return {state};
}

StandStateRefusal stand_state_refused(std::uint8_t state)
{
    if (before(Expansion::tbc))
        return {Opcode::SMSG_STANDSTATE_CHANGE_FAILURE_OBSOLETE, {}};
    return {Opcode::SMSG_STANDSTATE_UPDATE, write_stand_state_update(state)};
}

} // namespace cm::client
