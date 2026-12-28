// SPDX-License-Identifier: MIT
#include "game/client/packets/Movement.h"

#include "game/client/packets/Update.h"
#include "game/client/packets/Wire.h"

#include <cm/bytes/Writer.h>

#include <array>
#include <cmath>
#include <format>

namespace cm::client
{

namespace
{

bool finite(float v) noexcept
{
    return std::isfinite(v);
}

bool within_map(float v) noexcept
{
    return std::isfinite(v) && std::fabs(v) <= max_coordinate;
}

std::string hex(std::uint32_t v)
{
    return std::format("0x{:08x}", v);
}

constexpr float pi = 3.1415927f;
constexpr float two_pi = 6.2831853f;

} // namespace

cm::expected<MovementInfo, std::string> read_movement_info(bytes::Reader& r)
{
    bool const tbc = since(Expansion::tbc);
    bool const wotlk = since(Expansion::wotlk);
    MovementInfo m;
    auto const wire_flags = r.u32();
    m.flags = wire_flags;
    if (wotlk)
        m.flags2 = r.u16();
    else if (tbc)
        m.flags2 = r.u8();
    m.time = r.u32();
    m.x = r.f32();
    m.y = r.f32();
    m.z = r.f32();
    m.orientation = r.f32();
    if (!r.ok())
        return cm::unexpected(std::string{"movement: cut short"});
    if (!tbc)
    {
        if ((wire_flags & classic_no_swim_logic) != 0)
            m.flags2 = move_flag::flags2_known;
        m.flags = of_classic(wire_flags);
        if (to_classic(m.flags) != (wire_flags & ~classic_no_swim_logic))
            return cm::unexpected("movement: flags a client never sends (" + hex(wire_flags) + ")");
    }
    if (wotlk)
        m.flags &= ~move_flag::spline_enabled; // its client's, on a path of the server's: not told to the others
    if ((m.flags & ~move_flag::from_client) != 0)
        return cm::unexpected("movement: flags a client never sends (" + hex(wire_flags) + ")");
    if ((m.flags & move_flag::on_transport) != 0)
    {
        auto& t = m.transport;
        t.guid = wotlk ? read_packed_guid(r) : r.u64();
        t.x = r.f32();
        t.y = r.f32();
        t.z = r.f32();
        t.orientation = r.f32();
        if (tbc)
            t.time = r.u32();
        if (wotlk)
        {
            t.seat = r.u8();
            if ((m.flags2 & move_flag::flags2_interpolated) != 0)
                t.next_time = r.u32();
        }
    }
    if (pitched(detail::process_expansion(), m.flags, m.flags2))
        m.pitch = r.f32();
    m.fall_time = r.u32();
    if ((m.flags & move_flag::falling) != 0)
    {
        m.jump_vz = r.f32();
        m.jump_cos = r.f32();
        m.jump_sin = r.f32();
        m.jump_xy_speed = r.f32();
    }
    if ((m.flags & move_flag::spline_elevation) != 0)
        m.spline_elevation = r.f32();
    if (!r.ok())
        return cm::unexpected(std::string{"movement: cut short"});
    if (!within_map(m.x) || !within_map(m.y) || !within_map(m.z))
        return cm::unexpected(std::string{"movement: a position not finite, or beyond a map's edge"});
    if (!within_map(m.transport.x) || !within_map(m.transport.y) || !within_map(m.transport.z))
        return cm::unexpected(std::string{"movement: a place on a transport not finite, or beyond a map's size"});
    if (!finite(m.orientation) || !finite(m.pitch) || !finite(m.jump_vz) || !finite(m.jump_cos) ||
        !finite(m.jump_sin) || !finite(m.jump_xy_speed) || !finite(m.spline_elevation) ||
        !finite(m.transport.orientation))
        return cm::unexpected(std::string{"movement: a number not finite"});
    // What the others are told, bounded (their clients extrapolate from it).
    constexpr float slack = 0.001f;
    for (auto* const orientation : {&m.orientation, &m.transport.orientation})
    {
        if (std::fabs(*orientation) > 2 * two_pi + slack)
            return cm::unexpected(std::string{"movement: an orientation beyond two turns"});
        *orientation = std::fmod(*orientation, two_pi);
        if (*orientation < 0)
            *orientation += two_pi;
        if (*orientation >= two_pi) // a hair below 0, rounded
            *orientation = 0;
    }
    if (std::fabs(m.pitch) > (tbc ? two_pi : pi / 2) + slack)
        return cm::unexpected(std::string{"movement: a pitch beyond what its client gives"});
    if (std::fabs(m.pitch) > pi) // the same, by the shorter way
        m.pitch -= std::copysign(two_pi, m.pitch);
    if (std::fabs(m.jump_vz) > max_jump_speed || std::fabs(m.jump_xy_speed) > max_jump_speed)
        return cm::unexpected(std::string{"movement: a jump's speed beyond 100 yd/s"});
    if (m.jump_cos * m.jump_cos + m.jump_sin * m.jump_sin > 1.05f)
        return cm::unexpected(std::string{"movement: a jump's direction longer than a unit"});
    m.flags2 = static_cast<std::uint16_t>(m.flags2 & (wotlk ? move_flag::flags2_known_wotlk : move_flag::flags2_known));
    m.transport.next_time = 0; // announced by a bit that is not kept
    return m;
}

cm::expected<Moved, std::string> read_client_movement(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    Moved moved;
    if (since(Expansion::wotlk))
        moved.guid = read_packed_guid(r);
    auto m = read_movement_info(r);
    if (!m)
        return cm::unexpected(m.error());
    if (!r.at_end())
        return cm::unexpected(std::string{"movement: bytes after it"});
    moved.movement = *m;
    return moved;
}

cm::expected<MovementInfo, std::string> read_movement(std::span<const std::uint8_t> body)
{
    auto const moved = read_client_movement(body);
    if (!moved)
        return cm::unexpected(moved.error());
    return moved->movement;
}

template <link::Expansion E>
bool write_movement_info(std::vector<std::uint8_t>& out, MovementInfo const& m)
{
    constexpr bool tbc = E >= link::Expansion::tbc;
    constexpr bool wotlk = E >= link::Expansion::wotlk;
    bytes::Writer w{64};
    if constexpr (tbc)
        w.u32(m.flags);
    else
        w.u32(to_classic(m.flags) | ((m.flags2 & move_flag::flags2_known) != 0 ? classic_no_swim_logic : 0));
    if constexpr (wotlk)
        w.u16(m.flags2);
    else if constexpr (tbc)
        w.u8(static_cast<std::uint8_t>(m.flags2));
    w.u32(m.time);
    w.f32(m.x);
    w.f32(m.y);
    w.f32(m.z);
    w.f32(m.orientation);
    if ((m.flags & move_flag::on_transport) != 0)
    {
        auto const& t = m.transport;
        if constexpr (wotlk)
        {
            append(out, w);
            write_packed_guid(out, t.guid);
            w = bytes::Writer{64};
        }
        else
            w.u64(t.guid);
        w.f32(t.x);
        w.f32(t.y);
        w.f32(t.z);
        w.f32(t.orientation);
        if constexpr (tbc)
            w.u32(t.time);
        if constexpr (wotlk)
        {
            w.u8(t.seat);
            if ((m.flags2 & move_flag::flags2_interpolated) != 0)
                w.u32(t.next_time);
        }
    }
    if (pitched(E, m.flags, m.flags2))
        w.f32(m.pitch);
    w.u32(m.fall_time);
    if ((m.flags & move_flag::falling) != 0)
    {
        w.f32(m.jump_vz);
        w.f32(m.jump_cos);
        w.f32(m.jump_sin);
        w.f32(m.jump_xy_speed);
    }
    if ((m.flags & move_flag::spline_elevation) != 0)
        w.f32(m.spline_elevation);
    append(out, w);
    return true;
}

template <link::Expansion E>
bool write_moved(std::vector<std::uint8_t>& out, std::uint64_t guid, MovementInfo const& m)
{
    write_packed_guid(out, guid);
    return write_movement_info<E>(out, m);
}

template bool write_movement_info<link::Expansion::classic>(std::vector<std::uint8_t>&, MovementInfo const&);
template bool write_movement_info<link::Expansion::tbc>(std::vector<std::uint8_t>&, MovementInfo const&);
template bool write_movement_info<link::Expansion::wotlk>(std::vector<std::uint8_t>&, MovementInfo const&);
template bool write_moved<link::Expansion::classic>(std::vector<std::uint8_t>&, std::uint64_t, MovementInfo const&);
template bool write_moved<link::Expansion::tbc>(std::vector<std::uint8_t>&, std::uint64_t, MovementInfo const&);
template bool write_moved<link::Expansion::wotlk>(std::vector<std::uint8_t>&, std::uint64_t, MovementInfo const&);

void write_movement_info(std::vector<std::uint8_t>& out, MovementInfo const& m)
{
    switch (detail::process_expansion())
    {
    case Expansion::classic:
        write_movement_info<Expansion::classic>(out, m);
        break;
    case Expansion::tbc:
        write_movement_info<Expansion::tbc>(out, m);
        break;
    case Expansion::wotlk:
        write_movement_info<Expansion::wotlk>(out, m);
        break;
    }
}

std::vector<std::uint8_t> write_movement(MovementInfo const& m, std::uint64_t guid)
{
    std::vector<std::uint8_t> out;
    if (since(Expansion::wotlk))
        write_packed_guid(out, guid);
    write_movement_info(out, m);
    return out;
}

cm::expected<Moved, std::string> read_moved(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    Moved moved;
    moved.guid = read_packed_guid(r);
    if (!r.ok())
        return cm::unexpected(std::string{"moved: cut short"});
    auto m = read_movement_info(r);
    if (!m)
        return cm::unexpected(m.error());
    if (!r.at_end())
        return cm::unexpected(std::string{"moved: bytes after it"});
    moved.movement = *m;
    return moved;
}

cm::expected<TimeSkipped, std::string> read_time_skipped(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    TimeSkipped skipped;
    skipped.guid = since(Expansion::wotlk) ? read_packed_guid(r) : r.u64();
    skipped.ms = r.u32();
    if (!r.ok())
        return cm::unexpected(std::string{"time skipped: cut short"});
    if (!r.at_end())
        return cm::unexpected(std::string{"time skipped: bytes after it"});
    return skipped;
}

std::vector<std::uint8_t> write_time_skipped(TimeSkipped const& skipped)
{
    std::vector<std::uint8_t> out;
    bytes::Writer w{16};
    if (since(Expansion::wotlk))
        write_packed_guid(out, skipped.guid);
    else
        w.u64(skipped.guid);
    w.u32(skipped.ms);
    auto const view = w.view();
    out.insert(out.end(), view.begin(), view.end());
    return out;
}

void write_time_skipped_told(std::vector<std::uint8_t>& out, TimeSkipped const& skipped)
{
    write_packed_guid(out, skipped.guid);
    bytes::Writer w{4};
    w.u32(skipped.ms);
    auto const view = w.view();
    out.insert(out.end(), view.begin(), view.end());
}

cm::expected<TimeSkipped, std::string> read_time_skipped_told(std::span<const std::uint8_t> body)
{
    bytes::Reader r{body};
    TimeSkipped skipped;
    skipped.guid = read_packed_guid(r);
    skipped.ms = r.u32();
    if (!r.ok())
        return cm::unexpected(std::string{"time skipped told: cut short"});
    if (!r.at_end())
        return cm::unexpected(std::string{"time skipped told: bytes after it"});
    return skipped;
}

std::span<const MoveOpcode> move_opcodes() noexcept
{
    static constexpr std::array<MoveOpcode, 27> list{{
        {Opcode::MSG_MOVE_START_FORWARD},
        {Opcode::MSG_MOVE_START_BACKWARD},
        {Opcode::MSG_MOVE_STOP},
        {Opcode::MSG_MOVE_START_STRAFE_LEFT},
        {Opcode::MSG_MOVE_START_STRAFE_RIGHT},
        {Opcode::MSG_MOVE_STOP_STRAFE},
        {Opcode::MSG_MOVE_JUMP},
        {Opcode::MSG_MOVE_START_TURN_LEFT},
        {Opcode::MSG_MOVE_START_TURN_RIGHT},
        {Opcode::MSG_MOVE_STOP_TURN},
        {Opcode::MSG_MOVE_START_PITCH_UP},
        {Opcode::MSG_MOVE_START_PITCH_DOWN},
        {Opcode::MSG_MOVE_STOP_PITCH},
        {Opcode::MSG_MOVE_SET_RUN_MODE},
        {Opcode::MSG_MOVE_SET_WALK_MODE},
        {Opcode::MSG_MOVE_FALL_LAND},
        {Opcode::MSG_MOVE_START_SWIM},
        {Opcode::MSG_MOVE_STOP_SWIM},
        {Opcode::MSG_MOVE_SET_FACING},
        {Opcode::MSG_MOVE_SET_PITCH},
        {Opcode::MSG_MOVE_HEARTBEAT},
        {Opcode::MSG_MOVE_START_ASCEND},
        {Opcode::MSG_MOVE_STOP_ASCEND},
        {Opcode::MSG_MOVE_START_DESCEND},
        {Opcode::CMSG_MOVE_FALL_RESET, false},
        {Opcode::CMSG_MOVE_SET_FLY, false},
        {Opcode::CMSG_MOVE_CHNG_TRANSPORT, false},
    }};
    return list;
}

} // namespace cm::client
