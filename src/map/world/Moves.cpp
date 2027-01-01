// SPDX-License-Identifier: MIT
#include "map/world/Moves.h"

#include "game/client/packets/MoveOrders.h"
#include "map/Version.h"
#include "map/world/Aboard.h"
#include "map/world/Clocks.h"
#include "map/world/Controls.h"
#include "map/world/Death.h"
#include "map/world/Drives.h"
#include "map/world/Emotes.h"
#include "map/world/Flights.h"
#include "map/world/Orders.h"
#include "map/world/Retention.h"
#include "map/world/Shared.h"
#include "map/world/Sight.h"
#include "map/world/Travel.h"

#include <algorithm>
#include <utility>

namespace cm::map::world
{

namespace f = client::move_flag;
using client::MovementInfo;
using client::Opcode;
using link::Expansion;

namespace
{

constexpr std::uint32_t kept = f::root | f::water_walking | f::safe_fall | f::hover; // whatever it does, and wherever it is set down

constexpr std::uint32_t moves_per_second = 200; // more than any hand can do, or any mouse
constexpr std::int32_t most_ahead_ms = 500;     // of our clock: a client whose clock runs

struct Pace // of its movements
{
    std::int64_t second = 0;
    std::uint32_t moves = 0;
};

void tell_moved(MapCopy& m, entt::entity who, MovementInfo const& info, Opcode opcode, bool departs = false)
{
    Bytes body;
    in_version(m.shared().version, [&]<Expansion E>() { client::write_moved<E>(body, m.ref(who).guid, info); });
    tell_in_order(m, who, opcode, std::move(body), departs);
}

std::optional<MovementInfo> read_move(MapCopy& m, entt::entity who, std::span<const std::uint8_t> body)
{
    auto const guid = m.ref(who).guid;
    auto& pace = m.registry().get<Pace>(who);
    auto const second = std::chrono::duration_cast<std::chrono::seconds>(m.now().time_since_epoch()).count();
    if (std::exchange(pace.second, second) != second)
        pace.moves = 0;
    if (++pace.moves > moves_per_second)
    {
        if (pace.moves == moves_per_second + 1)
            m.shared().handlers.flooded(static_cast<Guid>(guid), "too many movements");
        return std::nullopt;
    }
    auto const read = client::read_client_movement(body);
    // 3.3.5a says whom it moves: nobody else than itself here.
    if (!read || (client::since(Expansion::wotlk) ? read->guid != guid : read->guid != 0))
        return std::nullopt;
    if (!stands_rooted(m, who))
        return read->movement;
    if (!may_turn(m, who))
        return std::nullopt;
    // It looks around, where it is.
    constexpr auto goes = f::forward | f::backward | f::strafe_left | f::strafe_right | f::falling | f::falling_far | f::ascending | f::descending;
    auto turned = read->movement;
    auto const& here = m.place(who);
    turned.x = here.x;
    turned.y = here.y;
    turned.z = here.z;
    turned.flags = (turned.flags & ~goes) | f::root;
    if (auto const berth = berth_of(m, who)) // and there on its ship, whatever it says
    {
        auto const look = (turned.flags & f::on_transport) != 0 ? turned.transport.orientation : berth->orientation;
        turned.flags |= f::on_transport;
        turned.transport = *berth;
        turned.transport.orientation = look;
    }
    return turned;
}

template <bool relayed>
void on_move(MapCopy& m, entt::entity who, Packet const& packet)
{
    if (auto const info = read_move(m, who, packet.body))
        move(m, who, *info, client::find_opcode(packet.number).value(), relayed);
}

// What its client did not simulate, a slow image: the others' clients must not play it.
void on_time_skipped(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const skipped = client::read_time_skipped(packet.body);
    auto& motion = m.registry().get<Motion>(who);
    if (!skipped || skipped->guid != m.ref(who).guid || !motion.moved)
        return;
    // No more than the time that went by.
    auto const room = static_cast<std::int32_t>(m.now_ms() + static_cast<std::uint32_t>(most_ahead_ms) - motion.told_ms);
    if (room <= 0 || skipped->ms == 0)
        return;
    auto const ms = std::min(skipped->ms, static_cast<std::uint32_t>(room));
    motion.told_ms += ms;
    Bytes told;
    client::write_time_skipped_told(told, {.guid = skipped->guid, .ms = ms});
    tell_in_order(m, who, Opcode::MSG_MOVE_TIME_SKIPPED, std::move(told), false);
}

void land(MapCopy& m, entt::entity who)
{
    auto const& place = m.place(who);
    Motion motion;
    motion.last.x = place.x;
    motion.last.y = place.y;
    motion.last.z = place.z;
    motion.last.orientation = place.orientation;
    motion.told_ms = m.now_ms();
    auto const* const aboard = m.registry().try_get<Aboard>(who);
    motion.ground = aboard != nullptr && aboard->ashore.map == m.key().map ? aboard->ashore.place : place;
    motion.top = place.z;
    m.registry().emplace<Motion>(who, motion);
    m.registry().emplace<Pace>(who);
}

// Where it stands on the ground; who is aboard a ship: Aboard.cpp.
void save(MapCopy const& m, entt::entity who, Character& rows)
{
    auto const& ground = m.registry().get<Motion>(who).ground;
    rows.place.map_id = static_cast<std::int32_t>(m.key().map);
    rows.place.pos_x = ground.x;
    rows.place.pos_y = ground.y;
    rows.place.pos_z = ground.z;
    rows.place.orientation = m.place(who).orientation;
}

} // namespace

MovementInfo motion_now(MapCopy const& m, entt::entity who)
{
    auto const& motion = m.registry().get<Motion>(who);
    auto out = motion.last;
    out.time = motion.told_ms + static_cast<std::uint32_t>(std::max(static_cast<std::int32_t>(m.now_ms() - motion.told_ms), 0));
    if (!motion.moved)
        out.flags &= kept;
    if (auto const berth = berth_of(m, who))
    {
        auto const& here = m.place(who); // its ship carried it since
        out.x = here.x;
        out.y = here.y;
        out.z = here.z;
        out.orientation = here.orientation;
        out.flags |= f::on_transport;
        out.transport = *berth;
    }
    return out;
}

void keep_mode(MapCopy& m, entt::entity who, std::uint32_t flag, bool on)
{
    auto& flags = m.registry().get<Motion>(who).last.flags;
    flags = on ? flags | flag : flags & ~flag;
}

void falls_from_here(MapCopy& m, entt::entity who)
{
    if (auto* const motion = m.registry().try_get<Motion>(who))
        motion->top = m.place(who).z;
}

void root_at_once(MapCopy& m, entt::entity who)
{
    m.registry().get<Motion>(who).last.flags = f::root;
}

void move(MapCopy& m, entt::entity who, MovementInfo info, Opcode told, bool relayed)
{
    if (is_driven(m, who) || is_flying(m, who))
        return; // it leads itself no more
    if (is_landing(m, who))
        return; // still where it was before it was sent elsewhere
    auto& motion = m.registry().get<Motion>(who);
    if (motion.moved && static_cast<std::int32_t>(info.time - motion.last.time) < 0)
        return; // older than the last one
    if ((info.flags & f::on_transport) != 0 && info.transport.guid != 0)
    {
        if (!board(m, who, info))
            return;
    }
    else // who leaves says so with the flag still, and nothing that carries it (since 2.4.3)
    {
        info.flags &= ~f::on_transport;
        info.transport = {};
        step_off(m, who);
    }

    Place const place{info.x, info.y, info.z, info.orientation};
    m.put(who, place);
    auto const top = std::max(motion.top, place.z);
    bool const falls = (info.flags & (f::falling | f::falling_far)) != 0;
    motion.top = falls ? top : place.z;
    if (!falls && !is_aboard(m, who))
        motion.ground = place;
    // Up from its seat, and no more dancing.
    constexpr auto steps = f::forward | f::backward | f::strafe_left | f::strafe_right | f::falling | f::ascending | f::descending;
    if ((info.flags & steps) != 0)
    {
        stand(m, who, 0);
        m.set(who, client::Field::UNIT_NPC_EMOTESTATE, 0, m.by(who));
    }

    // Its time on our clock. The difference is taken again only when it stood, and for longer than the margin: changed on its way, or for a
    // step right after another, its others would see it jump.
    auto const now = m.now_ms();
    if (!motion.moved || (motion.still && m.now() - motion.heard >= m.shared().rules.margin))
        motion.delta = measured_delta(m, who).value_or(now - info.time);
    auto time = info.time + motion.delta;
    if (static_cast<std::int32_t>(time - now) > most_ahead_ms)
        time = now;
    if (static_cast<std::int32_t>(time - motion.told_ms) <= 0)
        time = motion.told_ms + 1;
    motion.last = info;
    motion.last.flags &= ~f::on_transport; // that is known of Aboard.h alone
    motion.last.transport = {};
    motion.moved = true;
    motion.told_ms = time;
    motion.heard = m.now();
    if (!relayed)
        return;
    bool const stood = std::exchange(motion.still, (info.flags & f::in_motion) == 0);
    info.time = time;
    tell_moved(m, who, info, told, stood && !motion.still);
    if (told == Opcode::MSG_MOVE_FALL_LAND)
        fall(m, who, top - place.z);
}

void halt(MapCopy& m, entt::entity who)
{
    auto info = motion_now(m, who);
    info.flags = (info.flags & ~(f::in_motion | f::falling_far)) | f::root;
    info.jump_xy_speed = 0;
    auto& motion = m.registry().get<Motion>(who);
    motion.last.flags = info.flags & ~f::on_transport;
    motion.told_ms = info.time;
    motion.still = true;
    let_go(m, who);
    tell_moved(m, who, info, Opcode::MSG_MOVE_ROOT);
}

void carry(MapCopy& m, entt::entity who, Place const& place)
{
    auto& motion = m.registry().get<Motion>(who);
    motion.last.flags &= kept;
    motion.last.x = place.x;
    motion.last.y = place.y;
    motion.last.z = place.z;
    motion.last.orientation = place.orientation;
    motion.told_ms = m.now_ms();
    motion.still = true;
    motion.top = place.z;
    m.put(who, place);
    if (is_aboard(m, who))
        move_aboard(m, who, place);
    else
        motion.ground = place;
}

MovementInfo set_down(MapCopy& m, entt::entity who, Place const& place)
{
    auto const before = motion_now(m, who);
    step_off(m, who);
    MovementInfo info;
    info.flags = before.flags & kept;
    info.time = before.time;
    info.x = place.x;
    info.y = place.y;
    info.z = place.z;
    info.orientation = place.orientation;
    auto& motion = m.registry().get<Motion>(who);
    auto const its_time = motion.last.time;
    motion.last = info;
    motion.last.time = its_time;
    motion.told_ms = info.time;
    motion.still = true;
    motion.ground = place;
    motion.top = place.z;
    m.put(who, place);
    let_go(m, who);
    tell_moved(m, who, info, Opcode::MSG_MOVE_TELEPORT);
    return info;
}

void moves(Subjects& to)
{
    for (auto const& one : client::move_opcodes())
        to.packet(one.opcode, one.relayed ? &on_move<true> : &on_move<false>);
    to.packet(Opcode::CMSG_MOVE_TIME_SKIPPED, &on_time_skipped);
    to.lands(&land);
    to.saves(&save);
}

} // namespace cm::map::world
