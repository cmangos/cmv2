// SPDX-License-Identifier: MIT
#include "map/world/Fighting.h"

#include "map/world/Death.h"
#include "map/world/Duels.h"
#include "map/world/Flights.h"
#include "map/world/Happenings.h"
#include "map/world/Shared.h"
#include "map/world/Stats.h"
#include "map/world/Subjects.h"

#include <chrono>

namespace cm::map::world
{

using client::Field;
using namespace std::chrono_literals;

namespace
{

constexpr Clock::duration beat = 2s;

struct Fights
{
    Clock::time_point last; // hostile thing
    std::uint64_t deadline = 0;
};

// The first beat of the server from then on. Not the same for all, as for what comes back to them: not all in the same turn.
Clock::time_point beat_from(Clock::time_point at, std::uint64_t guid)
{
    Clock::time_point const first{std::chrono::milliseconds{guid % 20 * 100}};
    auto const beats = (at - first + beat - Clock::duration{1}) / beat;
    return first + beats * beat;
}

Clock::time_point its_end(MapCopy const& m, entt::entity who, Fights const& its)
{
    return beat_from(its.last + time_of(m, rules::Rule::combat_leave_time), m.ref(who).guid);
}

// One is set at a time: a blow only moves the hour, that is looked at again when it comes.
void look(MapCopy& m, entt::entity who, Deadline const& deadline)
{
    auto* const its = m.registry().try_get<Fights>(who);
    if (its == nullptr || its->deadline != deadline.number)
        return;
    if (auto const end = its_end(m, who, *its); end > m.now())
        its->deadline = m.later(end, who, &look);
    else
        stop_fighting(m, who);
}

void enter(MapCopy& m, entt::entity who, entt::entity with)
{
    if (life_of(m, who) != Life::alive)
        return;
    if (auto* const its = m.registry().try_get<Fights>(who))
    {
        its->last = m.now();
        return;
    }
    auto& its = m.registry().emplace<Fights>(who, Fights{.last = m.now()});
    its.deadline = m.later(its_end(m, who, its), who, &look);
    count_powers(m, who); // its rage goes away no more
    m.set(who, Field::UNIT_FIELD_FLAGS, m.get(who, Field::UNIT_FIELD_FLAGS) | in_combat_flag, m.by(with));
    happened(m, CombatBegan{.who = m.ref(who), .with = m.ref(with)});
}

} // namespace

bool in_combat(MapCopy const& m, entt::entity who)
{
    return (m.get(who, Field::UNIT_FIELD_FLAGS) & in_combat_flag) != 0;
}

bool may_strike(MapCopy const& m, entt::entity who, entt::entity whom)
{
    if (is_flying(m, who) || is_flying(m, whom))
        return false;
    if (are_fighting(m, who, whom))
        return true;
    auto const* const foes = m.registry().ctx().find<Foes>();
    return foes != nullptr && foes->are(who, whom);
}

void fight(MapCopy& m, entt::entity who, entt::entity whom)
{
    enter(m, who, whom);
    enter(m, whom, who);
}

void stop_fighting(MapCopy& m, entt::entity who)
{
    if (m.registry().remove<Fights>(who) == 0)
        return;
    count_powers(m, who);
    m.set(who, Field::UNIT_FIELD_FLAGS, m.get(who, Field::UNIT_FIELD_FLAGS) & ~in_combat_flag, m.by(who));
    happened(m, CombatEnded{.who = m.ref(who)});
}

void fighting(Subjects& to)
{
    to.departs(&stop_fighting);
    to.leaves(&stop_fighting);
}

} // namespace cm::map::world
