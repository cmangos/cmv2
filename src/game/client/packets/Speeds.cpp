// SPDX-License-Identifier: MIT
#include "game/client/packets/Speeds.h"

#include "game/client/packets/Update.h"

#include <cm/bytes/Reader.h>

#include <bit>
#include <cmath>

namespace cm::client
{

namespace
{

void append_u32(std::vector<std::uint8_t>& out, std::uint32_t value)
{
    for (int shift = 0; shift < 32; shift += 8)
        out.push_back(static_cast<std::uint8_t>(value >> shift));
}

void append_float(std::vector<std::uint8_t>& out, float value)
{
    append_u32(out, std::bit_cast<std::uint32_t>(value));
}

bool has_a_byte(Pace pace) // which no client reads
{
    return pace == Pace::run && since(Expansion::tbc);
}

} // namespace

std::vector<std::uint8_t> write_pace_order(Pace pace, PaceOrder const& order)
{
    auto out = write_move_order(order.order);
    if (has_a_byte(pace))
        out.push_back(1);
    append_float(out, order.speed);
    return out;
}

cm::expected<PaceOrder, std::string> read_pace_order(Pace pace, std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    PaceOrder out;
    out.order.guid = read_packed_guid(r);
    out.order.counter = r.u32();
    if (has_a_byte(pace))
        r.u8();
    out.speed = std::bit_cast<float>(r.u32());
    if (!r.ok() || !r.at_end())
        return cm::unexpected(std::string{"an order of speed: cut short, or bytes after it"});
    return out;
}

cm::expected<PaceAck, std::string> read_pace_ack(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    PaceAck out;
    out.order.guid = since(Expansion::wotlk) ? read_packed_guid(r) : r.u64();
    out.order.counter = r.u32();
    if (!r.ok())
        return cm::unexpected(std::string{"an order of speed, obeyed: cut short"});
    auto const movement = read_movement_info(r);
    if (!movement)
        return cm::unexpected(movement.error());
    out.movement = *movement;
    out.speed = std::bit_cast<float>(r.u32());
    if (!r.ok() || !r.at_end() || !std::isfinite(out.speed))
        return cm::unexpected(std::string{"an order of speed, obeyed: no speed, or bytes after it"});
    return out;
}

std::vector<std::uint8_t> write_pace_ack(PaceAck const& ack)
{
    auto out = write_move_order_ack({.guid = ack.order.guid, .counter = ack.order.counter, .movement = ack.movement});
    append_float(out, ack.speed);
    return out;
}

std::vector<std::uint8_t> write_pace_told(std::uint64_t guid, MovementInfo const& movement, float speed)
{
    std::vector<std::uint8_t> out;
    write_packed_guid(out, guid);
    write_movement_info(out, movement);
    append_float(out, speed);
    return out;
}

} // namespace cm::client
