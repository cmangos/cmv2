// SPDX-License-Identifier: MIT
#include "map/world/Orders.h"

#include "game/client/packets/MoveOrders.h"
#include "map/world/Emotes.h"
#include "map/world/Logout.h"
#include "map/world/Moves.h"
#include "map/world/Shared.h"
#include "map/world/Subjects.h"

#include <algorithm>
#include <optional>
#include <utility>

namespace cm::map::world
{

namespace f = client::move_flag;
using client::Opcode;

namespace
{

constexpr std::size_t orders_kept = 16;

struct Orders
{
    struct Order // not obeyed yet
    {
        std::uint32_t counter = 0;
        bool root = false;
    };
    std::uint32_t given = 0;
    std::vector<Order> pending;
    bool rooted = false;
    std::uint64_t patience = 0; // the deadline of the last one
    bool next_waits = false;    // for the end of this turn: root_behind_the_fields()
    std::optional<std::uint32_t> waits{}; // the counter of the one that does
};

void send_what_waits(MapCopy& m, entt::entity who)
{
    if (auto const counter = std::exchange(m.registry().get<Orders>(who).waits, std::nullopt))
        m.send(who, Opcode::SMSG_FORCE_MOVE_ROOT, client::write_move_order({.guid = m.ref(who).guid, .counter = *counter}));
}

// It does not say: it stands where it was. One that falls obeys when it touches the ground, however long that takes;
// who logs out did not fall when it asked.
void give_up(MapCopy& m, entt::entity who, Deadline const& deadline)
{
    auto& orders = m.registry().get<Orders>(who);
    if (deadline.number != orders.patience || !orders.rooted || orders.pending.empty())
        return;
    if ((m.registry().get<Motion>(who).last.flags & (f::falling | f::falling_far)) != 0 && !is_leaving(m, who))
    {
        orders.patience = m.later(m.now() + m.shared().rules.order, who, &give_up);
        return;
    }
    orders.pending.clear();
    halt(m, who);
}

template <bool root>
void on_ack(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const ack = client::read_move_order_ack(packet.body);
    if (!ack || ack->guid != m.ref(who).guid)
        return;
    auto& pending = m.registry().get<Orders>(who).pending;
    auto const order = std::ranges::find_if(pending, [&](Orders::Order const& one) { return one.counter == ack->counter && one.root == root; });
    if (order == pending.end())
        return;
    pending.erase(pending.begin(), order + 1); // those before it too
    auto const& said = ack->movement;
    if (!said)
        return root ? halt(m, who) : void();
    auto info = *said;
    info.flags = root ? (info.flags & ~(f::in_motion | f::falling_far)) | f::root : info.flags & ~f::root;
    auto const seat = stand_state(m, who);
    move(m, who, info, root ? Opcode::MSG_MOVE_ROOT : Opcode::MSG_MOVE_UNROOT, true);
    stand(m, who, seat);
}

} // namespace

void order_root(MapCopy& m, entt::entity who, bool root)
{
    auto& orders = m.registry().get<Orders>(who);
    orders.rooted = root;
    orders.patience = m.later(m.now() + m.shared().rules.order, who, &give_up);
    if (orders.pending.size() >= orders_kept)
        orders.pending.erase(orders.pending.begin()); // a client that obeys none
    orders.pending.push_back({orders.given, root});
    auto const counter = next_order(m, who);
    if (root && orders.next_waits)
        orders.waits = counter;
    else
        m.send(who, root ? Opcode::SMSG_FORCE_MOVE_ROOT : Opcode::SMSG_FORCE_MOVE_UNROOT, client::write_move_order({.guid = m.ref(who).guid, .counter = counter}));
}

void root_behind_the_fields(MapCopy& m, entt::entity who)
{
    m.registry().get<Orders>(who).next_waits = true;
}

std::uint32_t next_order(MapCopy& m, entt::entity who)
{
    send_what_waits(m, who); // they come in their order
    return m.registry().get<Orders>(who).given++;
}

bool stands_rooted(MapCopy const& m, entt::entity who)
{
    auto const& orders = m.registry().get<Orders>(who);
    return orders.rooted && orders.pending.empty();
}

void orders(Subjects& to)
{
    to.packet(Opcode::CMSG_FORCE_MOVE_ROOT_ACK, &on_ack<true>);
    to.packet(Opcode::CMSG_FORCE_MOVE_UNROOT_ACK, &on_ack<false>);
    to.lands([](MapCopy& m, entt::entity who) { m.registry().emplace<Orders>(who); });
    to.step(Step::send, [](MapCopy& m) { // after sight, that tells the fields
        for (auto&& [who, its] : m.registry().view<Orders>().each())
            if (std::exchange(its.next_waits, false))
                send_what_waits(m, who);
    });
}

} // namespace cm::map::world
