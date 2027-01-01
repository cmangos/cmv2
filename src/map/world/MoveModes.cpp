// SPDX-License-Identifier: MIT
#include "map/world/MoveModes.h"

#include "game/client/packets/MoveOrders.h"
#include "map/world/AuraEffects.h"
#include "map/world/AuraRules.h"
#include "map/world/Moves.h"
#include "map/world/Orders.h"
#include "map/world/Subjects.h"

#include <array>

namespace cm::map::world
{

namespace f = client::move_flag;
using client::Opcode;

namespace
{

struct Mode
{
    std::uint16_t aura = 0;
    std::uint32_t flag = 0; // of a movement
    Opcode begins{};
    Opcode ends{};
    Opcode obeyed{};
    Opcode told{}; // to the others
};
// In the order of the official servers, whatever that of the effects of a spell.
constexpr std::array modes{
    Mode{aura_kind::walks_on_water, f::water_walking, Opcode::SMSG_MOVE_WATER_WALK, Opcode::SMSG_MOVE_LAND_WALK, Opcode::CMSG_MOVE_WATER_WALK_ACK, Opcode::MSG_MOVE_WATER_WALK},
    Mode{aura_kind::falls_slowly, f::safe_fall, Opcode::SMSG_MOVE_FEATHER_FALL, Opcode::SMSG_MOVE_NORMAL_FALL, Opcode::CMSG_MOVE_FEATHER_FALL_ACK, Opcode::MSG_MOVE_FEATHER_FALL},
    Mode{aura_kind::hovers, f::hover, Opcode::SMSG_MOVE_SET_HOVER, Opcode::SMSG_MOVE_UNSET_HOVER, Opcode::CMSG_MOVE_HOVER_ACK, Opcode::MSG_MOVE_HOVER},
};
constexpr Mode const& on_water = modes.front();

struct Moving // on this map
{
    std::uint32_t is = 0; // flags: what its client was last ordered
    bool a_ghost = false;
    bool there = false; // its client has its player: before, it would not know whom the order is for
};

void order(MapCopy& m, entt::entity who, Mode const& mode, bool on)
{
    auto const counter = next_order(m, who);
    m.send(who, on ? mode.begins : mode.ends, client::write_move_order({.guid = m.ref(who).guid, .counter = counter}));
    // Its client begins its fall again: what was behind it does not count.
    if (mode.flag != f::water_walking)
        falls_from_here(m, who);
}

// It says it obeyed: where it is counts.
void on_ack(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const ack = client::read_move_mode_ack(packet.body);
    if (!ack || ack->guid != m.ref(who).guid || !ack->movement)
        return;
    auto const opcode = client::find_opcode(packet.number).value();
    for (auto const& mode : modes)
        if (mode.obeyed == opcode)
        {
            // It may fall, from no height: as a heartbeat, the clients of the others would play that fall with the speed of its last jump.
            if (!stands_rooted(m, who))
                move(m, who, *ack->movement, mode.told, true);
            keep_mode(m, who, mode.flag, (m.registry().get<Moving>(who).is & mode.flag) != 0);
            if (mode.flag != f::water_walking)
                falls_from_here(m, who);
        }
}

void arrive(MapCopy& m, entt::entity who)
{
    m.registry().get<Moving>(who).there = true;
    refresh_move_modes(m, who);
}

} // namespace

void refresh_move_modes(MapCopy& m, entt::entity who)
{
    auto* const its = m.registry().try_get<Moving>(who);
    if (its == nullptr || !its->there)
        return;
    auto const before = its->is;
    std::uint32_t now = its->a_ghost ? on_water.flag : 0;
    for (auto const& mode : modes)
        each_effect(m, who, mode.aura, [&](auto const&...) { now |= mode.flag; });
    its->is = now;
    for (auto const& mode : modes)
        if (((before ^ now) & mode.flag) != 0)
            order(m, who, mode, (now & mode.flag) != 0);
}

void walks_as_a_ghost(MapCopy& m, entt::entity who, bool on)
{
    auto& its = m.registry().get<Moving>(who);
    its.a_ghost = on;
    refresh_move_modes(m, who);
}

void move_modes(Subjects& to)
{
    for (auto const& mode : modes)
        to.packet(mode.obeyed, &on_ack);
    to.lands([](MapCopy& m, entt::entity who) { m.registry().emplace<Moving>(who); });
    to.arrived(&arrive);
}

} // namespace cm::map::world
