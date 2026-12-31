// SPDX-License-Identifier: MIT
#include "map/world/Logout.h"

#include "game/client/packets/MoveOrders.h"
#include "game/client/packets/World.h"
#include "map/world/Death.h"
#include "map/world/Duels.h"
#include "map/world/Emotes.h"
#include "map/world/Fighting.h"
#include "map/world/Moves.h"
#include "map/world/Orders.h"
#include "map/world/Shared.h"

namespace cm::map::world
{

namespace f = client::move_flag;
using client::Field;
using client::Opcode;

namespace
{

constexpr std::uint32_t frozen = 0x00040000; // UNIT_FIELD_FLAGS, while it logs out
constexpr std::uint32_t logging_out = 0x04;  // PLAYER_FIELD_BYTES, likewise

struct Leaving
{
    std::uint64_t deadline = 0;
};

void leave(MapCopy& m, entt::entity who, Deadline const& deadline)
{
    if (auto const* const leaving = m.registry().try_get<Leaving>(who); leaving != nullptr && leaving->deadline == deadline.number)
        m.shared().leaving.push_back(static_cast<Guid>(m.ref(who).guid));
}

void mark(MapCopy& m, entt::entity who, Field field, std::uint32_t bit, bool on)
{
    auto const before = m.get(who, field);
    m.set(who, field, on ? before | bit : before & ~bit, m.by(who));
}

void on_logout(MapCopy& m, entt::entity who, Packet const& /*empty*/)
{
    auto& r = m.registry();
    auto const flags = r.get<Motion>(who).last.flags;
    if ((flags & (f::falling | f::falling_far)) != 0 || in_combat(m, who) || is_in_a_duel(m, who))
        return m.send(who, Opcode::SMSG_LOGOUT_RESPONSE, client::write_logout_response(1, false)); // "you can't do that right now"
    bool const at_once = r.get<Client>(who).account.security >= game_master || time_of(m, rules::Rule::logout_time).count() == 0;
    m.send(who, Opcode::SMSG_LOGOUT_RESPONSE, client::write_logout_response(0, at_once));
    bool const already = is_leaving(m, who);
    if (at_once || !already)
        r.emplace_or_replace<Leaving>(who, m.later(at_once ? m.now() : m.now() + time_of(m, rules::Rule::logout_time), who, &leave));
    if (at_once || already || life_of(m, who) == Life::dead) // it lies there, rooted already
        return;
    if (stand_state(m, who) == 0) // else it is told nothing: it sits already
    {
        if ((flags & (f::in_motion | f::swimming)) == 0)
            stand(m, who, 1);
        m.send(who, Opcode::SMSG_STANDSTATE_UPDATE, client::write_stand_state_update(stand_state(m, who)));
    }
    order_root(m, who, true);
    mark(m, who, Field::UNIT_FIELD_FLAGS, frozen, true);
    mark(m, who, Field::PLAYER_FIELD_BYTES, logging_out, true);
}

// It sits still: its client asks to get up, when its player wants to go. False: it was not leaving.
bool stay(MapCopy& m, entt::entity who)
{
    if (m.registry().remove<Leaving>(who) == 0 || life_of(m, who) == Life::dead)
        return false;
    mark(m, who, Field::UNIT_FIELD_FLAGS, frozen, false);
    mark(m, who, Field::PLAYER_FIELD_BYTES, logging_out, false);
    return true;
}

void on_cancel(MapCopy& m, entt::entity who, Packet const& /*empty*/)
{
    if (stay(m, who))
        order_root(m, who, false);
    m.send(who, Opcode::SMSG_LOGOUT_CANCEL_ACK, {});
}

} // namespace

bool is_leaving(MapCopy const& m, entt::entity who)
{
    return m.registry().all_of<Leaving>(who);
}

void logout(Subjects& to)
{
    to.packet(Opcode::CMSG_LOGOUT_REQUEST, &on_logout);
    to.packet(Opcode::CMSG_LOGOUT_CANCEL, &on_cancel);
    to.departs([](MapCopy& m, entt::entity who) { // its client gives it up too, and forgets it was rooted
        if (stay(m, who))
            stand(m, who, 0);
    });
}

} // namespace cm::map::world
