// SPDX-License-Identifier: MIT
#include "map/world/Film.h"

#include "map/world/Death.h"
#include "map/world/Logout.h"
#include "map/world/Orders.h"
#include "map/world/Shared.h"

#include <chrono>

namespace cm::map::world
{

using client::Opcode;

namespace
{

using namespace std::chrono_literals;
constexpr auto longest = 5min; // more than any film: a client that never says it is over would leave its player rooted

struct Film // until it is over; who leaves for another map forgets it, as its client does that it was rooted
{
    std::uint32_t id = 0;
};

// It never played: as the character screen tells its client, which waits for the film then.
void enter(MapCopy& m, entt::entity who)
{
    auto const& character = m.registry().get<Character>(who);
    auto const& shared = m.shared();
    if (character.progress.played_total != 0)
        return;
    if (auto const id = shared.tables->film(shared.version, character.identity.race, character.identity.class_id); id != 0)
        m.registry().emplace<Film>(who, Film{id});
}

void is_over(MapCopy& m, entt::entity who)
{
    if (m.registry().remove<Film>(who) != 0 && !is_leaving(m, who) && life_of(m, who) != Life::dead) // else it is rooted for that too
        order_root(m, who, false);
}

void arrive(MapCopy& m, entt::entity who)
{
    if (!m.registry().all_of<Film>(who))
        return;
    order_root(m, who, true);
    m.later(m.now() + longest, who, [](MapCopy& map, entt::entity whose, Deadline const&) { is_over(map, whose); });
}

void on_over(MapCopy& m, entt::entity who, Packet const& /*empty*/)
{
    is_over(m, who);
}

} // namespace

std::uint32_t film_of(MapCopy const& m, entt::entity who)
{
    auto const* const its = m.registry().try_get<Film>(who);
    return its == nullptr ? 0 : its->id;
}

void film(Subjects& to)
{
    to.packet(Opcode::CMSG_COMPLETE_CINEMATIC, &on_over);
    to.enters(&enter);
    to.arrived(&arrive);
}

} // namespace cm::map::world
