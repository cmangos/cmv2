// SPDX-License-Identifier: MIT
#include "map/world/Controllers.h"

#include "game/client/packets/Movement.h"
#include "game/client/packets/Paths.h"
#include "game/client/packets/Speeds.h"
#include "map/world/Death.h"
#include "map/world/Drives.h"
#include "map/world/Fighting.h"
#include "map/world/Flights.h"
#include "map/world/Happenings.h"
#include "map/world/Moves.h"
#include "map/world/Shared.h"
#include "map/world/Subjects.h"
#include "map/world/Travel.h"

#include <algorithm>
#include <utility>
#include <vector>

namespace cm::map::world
{

using client::Opcode;

namespace
{

struct Controlled
{
    std::shared_ptr<Controller> by; // shared: it may be replaced while it is called
};

std::shared_ptr<Controller> shared_controller_of(MapCopy const& m, entt::entity who)
{
    auto const* const its = who == entt::null ? nullptr : m.registry().try_get<Controlled>(who);
    return its == nullptr ? nullptr : its->by;
}

void tell_control(MapCopy& m, entt::entity who, bool its_client)
{
    m.send(who, Opcode::SMSG_CLIENT_CONTROL_UPDATE, client::write_client_control(m.ref(who).guid, its_client));
}

// What its client had begun would never end, its client being heard no more.
void stop_where_it_is(MapCopy& m, entt::entity who)
{
    if ((motion_now(m, who).flags & client::move_flag::in_motion) == 0)
        return;
    auto const here = m.place(who);
    set_down(m, who, here);
    order_way(m, who, {.from = {.x = here.x, .y = here.y, .z = here.z}, .points = {}, .ms = 0, .turned = {}});
}

void tick(MapCopy& m)
{
    std::vector<EntityRef> all; // one may take another out of the world
    for (auto&& [who, its] : m.registry().view<Controlled const>().each())
        if (!its.by->is_player_controller())
            all.push_back(m.ref(who));
    std::ranges::sort(all);
    for (auto const& one : all)
        if (auto const who = m.find(one); auto const by = shared_controller_of(m, who))
            by->tick({m, who});
}

template <class F>
void tell(MapCopy& m, EntityRef whom, F const& f)
{
    auto const who = m.find(whom);
    if (auto const by = shared_controller_of(m, who))
        f(*by, Actor{m, who});
}

} // namespace

// --- Actor ---

bool Actor::is_alive() const
{
    return life_of(m_map, m_entity) == Life::alive;
}

bool Actor::is_in_combat() const
{
    return in_combat(m_map, m_entity);
}

bool Actor::has_client() const
{
    auto const* const client = m_map.registry().try_get<Client>(m_entity);
    return client != nullptr && client->session != no_session;
}

bool Actor::act(Opcode opcode, std::span<const std::uint8_t> body) const
{
    auto const number = client::wire(opcode);
    auto const where = is_on_the_road(m_map, m_entity) ? On::the_road_too : On::a_map;
    auto const handler = number ? m_map.shared().subjects.find(*number, where) : nullptr;
    if (handler == nullptr)
        return false;
    handler(m_map, m_entity, {.number = *number, .body = body});
    return true;
}

// --- Who has it ---

// Its answers to the server are needed whoever leads it: where it was sent, that it stands rooted, its clock. What it only asks is for who watches.
// Not CMSG_TAXIQUERYAVAILABLENODES, which learns the node, nor CMSG_GET_MAIL_LIST, which holds the mail of its character.
bool AIController::accepts_client_packet(Opcode opcode) const
{
    switch (opcode)
    {
    case Opcode::CMSG_MESSAGECHAT:
    case Opcode::CMSG_LOGOUT_REQUEST:
    case Opcode::CMSG_LOGOUT_CANCEL:
    case Opcode::CMSG_TIME_SYNC_RESP:
    case Opcode::CMSG_ZONEUPDATE:
    // What it only asks.
    case Opcode::CMSG_CREATURE_QUERY:
    case Opcode::CMSG_GAMEOBJECT_QUERY:
    case Opcode::CMSG_GMTICKET_GETTICKET:
    case Opcode::CMSG_INSPECT:
    case Opcode::CMSG_ITEM_NAME_QUERY:
    case Opcode::CMSG_ITEM_QUERY_SINGLE:
    case Opcode::CMSG_ITEM_TEXT_QUERY:
    case Opcode::CMSG_MEETINGSTONE_INFO:
    case Opcode::CMSG_NAME_QUERY:
    case Opcode::CMSG_PLAYED_TIME:
    case Opcode::CMSG_QUERY_INSPECT_ACHIEVEMENTS:
    case Opcode::CMSG_QUERY_TIME:
    case Opcode::CMSG_REQUEST_RAID_INFO:
    case Opcode::CMSG_TAXINODE_STATUS_QUERY:
    case Opcode::MSG_CORPSE_QUERY:
    case Opcode::MSG_INSPECT_HONOR_STATS:
    case Opcode::MSG_QUERY_NEXT_MAIL_TIME: return true;
    default: return client::to_string(opcode).ends_with("_ACK");
    }
}

Controller* controller_of(MapCopy const& m, entt::entity who)
{
    return shared_controller_of(m, who).get();
}

void possess(MapCopy& m, entt::entity who, std::shared_ptr<Controller> controller)
{
    auto* const its = m.registry().try_get<Controlled>(who);
    if (its == nullptr || !controller || its->by == controller)
        return;
    auto const ref = m.ref(who);
    auto const before = std::exchange(its->by, controller);
    before->on_unpossess({m, who});
    if (m.find(ref) == entt::null || shared_controller_of(m, who) != controller)
        return; // it did something else meanwhile
    if (!controller->is_player_controller() && before->is_player_controller())
    {
        tell_control(m, who, false);
        if (!is_driven(m, who) && !is_flying(m, who))
            stop_where_it_is(m, who);
    }
    else if (controller->is_player_controller() && !before->is_player_controller() && !is_driven(m, who) && !is_flying(m, who)) // else once that is over
        tell_control(m, who, true);
    controller->on_possess({m, who});
}

void unpossess(MapCopy& m, entt::entity who)
{
    if (auto const by = shared_controller_of(m, who); by && !by->is_player_controller())
        possess(m, who, std::make_shared<PlayerController>());
}

bool hears_its_client(MapCopy const& m, entt::entity who, std::uint16_t packet)
{
    auto const by = shared_controller_of(m, who);
    if (!by || by->is_player_controller())
        return true;
    auto const opcode = client::find_opcode(packet);
    return opcode && by->accepts_client_packet(*opcode);
}

void reclaim_control_from_client(MapCopy& m, entt::entity who)
{
    tell_control(m, who, false);
}

void pass_control_to_client(MapCopy& m, entt::entity who)
{
    if (!Actor{m, who}.has_client())
        return;
    if (auto const by = shared_controller_of(m, who); !by || by->is_player_controller())
        tell_control(m, who, true);
}

void controllers(Subjects& to)
{
    to.enters([](MapCopy& m, entt::entity who) { m.registry().emplace<Controlled>(who, std::make_shared<PlayerController>()); });
    to.carries<Controlled>();
    to.arrived([](MapCopy& m, entt::entity who) { // on each map, its client has the control again
        if (auto const by = shared_controller_of(m, who); by && !by->is_player_controller())
            tell_control(m, who, false);
    });
    to.leaves([](MapCopy& m, entt::entity who) {
        if (auto const by = shared_controller_of(m, who))
            by->on_unpossess({m, who});
    });
    to.step(Step::act, &tick);
    to.hears<CombatBegan>([](MapCopy& m, CombatBegan const& it) { tell(m, it.who, [&](Controller& by, Actor const& actor) { by.on_combat_start(actor, it.with); }); });
    to.hears<CombatEnded>([](MapCopy& m, CombatEnded const& it) { tell(m, it.who, [](Controller& by, Actor const& actor) { by.on_combat_end(actor); }); });
    to.hears<Died>([](MapCopy& m, Died const& it) { tell(m, it.who, [](Controller& by, Actor const& actor) { by.on_death(actor); }); });
    to.hears<LivesAgain>([](MapCopy& m, LivesAgain const& it) { tell(m, it.who, [](Controller& by, Actor const& actor) { by.on_alive(actor); }); });
}

} // namespace cm::map::world
