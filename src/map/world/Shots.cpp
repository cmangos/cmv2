// SPDX-License-Identifier: MIT
#include "map/world/Shots.h"

#include "map/world/Death.h"
#include "map/world/Fighting.h"
#include "map/world/Happenings.h"
#include "map/world/Moves.h"
#include "map/world/Shared.h"
#include "map/world/Spells.h"
#include "map/world/Stats.h"
#include "map/world/Subjects.h"

#include <algorithm>
#include <chrono>
#include <optional>
#include <utility>

namespace cm::map::world
{

namespace f = client::move_flag;
using std::chrono::milliseconds;
using namespace std::chrono_literals;

namespace
{

constexpr auto to_aim = 500ms;
constexpr auto again_in = 100ms;
constexpr std::uint32_t travels = f::forward | f::backward | f::strafe_left | f::strafe_right | f::falling | f::falling_far;

struct Shots // of who shot once on this map: the time of its weapon goes on when it stops
{
    std::optional<Shooting> what;
    Clock::time_point next{}; // the time of the weapon is over
    Clock::time_point aimed{}; // it stood still for long enough
    milliseconds time{};
    std::uint64_t deadline = 0;
};

milliseconds time_of_shot(MapCopy const& m, entt::entity who)
{
    auto const* const stats = stats_of(m, who);
    return milliseconds{stats == nullptr ? 0U : stats->attacks[cm::stats::attack::ranged].time_ms};
}

bool is_put_off(MapCopy const& m, entt::entity who)
{
    auto const* const motion = m.registry().try_get<Motion>(who);
    return is_casting(m, who) || (motion != nullptr && (motion->last.flags & travels) != 0);
}

void look(MapCopy& m, entt::entity who, Deadline const& deadline);

void arm(MapCopy& m, entt::entity who, Shots& its)
{
    // From when a step would count.
    auto const from = std::max(its.next, its.aimed) - to_aim;
    its.deadline = m.later(from > m.now() ? from : std::min(std::max(its.next, its.aimed), m.now() + again_in), who, &look);
}

void look(MapCopy& m, entt::entity who, Deadline const& deadline)
{
    auto* its = m.registry().try_get<Shots>(who);
    if (its == nullptr || !its->what || its->deadline != deadline.number)
        return;
    auto const what = *its->what;
    auto const on = m.find(what.on);
    if (on == entt::null || !m.registry().all_of<Player>(on) || life_of(m, on) != Life::alive || !may_strike(m, who, on))
    {
        stop_shooting(m, who);
        return;
    }
    if (is_put_off(m, who))
    {
        if (what.stopped_by_a_step)
        {
            stop_shooting(m, who);
            return;
        }
        its->aimed = m.now() + to_aim;
    }
    else if (its->next <= m.now() && its->aimed <= m.now())
    {
        auto const due = std::max(its->next, its->aimed); // the time of the weapon runs from there, not from this turn
        bool const gone = what.shoot != nullptr && what.shoot(m, who, on, what);
        its = m.registry().try_get<Shots>(who);
        if (its == nullptr)
            return;
        if (gone)
            its->next = due + its->time;
        if (!its->what || its->deadline != deadline.number)
            return; // stopped, or another one
        if (!gone)
            its->next = m.now() + again_in;
    }
    arm(m, who, *its);
}

void died(MapCopy& m, Died const& it)
{
    if (auto const who = m.find(it.who); who != entt::null)
        stop_shooting(m, who);
}

void leave(MapCopy& m, entt::entity who)
{
    stop_shooting(m, who);
}

} // namespace

void begin_shooting(MapCopy& m, entt::entity who, Shooting const& what)
{
    stop_shooting(m, who);
    auto& its = m.registry().get_or_emplace<Shots>(who, Shots{.what = {}, .next = m.now()});
    its.what = what;
    its.time = time_of_shot(m, who);
    its.aimed = m.now() + to_aim;
    arm(m, who, its);
}

bool stop_shooting(MapCopy& m, entt::entity who)
{
    auto* const its = m.registry().try_get<Shots>(who);
    if (its == nullptr || !its->what)
        return false;
    auto const was = *std::exchange(its->what, std::nullopt);
    its->deadline = 0;
    if (was.over != nullptr)
        was.over(m, who, was);
    return true;
}

Shooting const* shooting_of(MapCopy const& m, entt::entity who)
{
    auto const* const its = m.registry().try_get<Shots>(who);
    return its == nullptr || !its->what ? nullptr : &*its->what;
}

void shot_time_changed(MapCopy& m, entt::entity who)
{
    auto* const its = m.registry().try_get<Shots>(who);
    if (its == nullptr)
        return;
    auto const time = time_of_shot(m, who);
    if (time == its->time)
        return;
    if (its->next > m.now())
        its->next = std::max(its->next + (time - its->time), m.now());
    its->time = time;
    if (its->what)
        arm(m, who, *its);
}

void shots(Subjects& to)
{
    to.hears<Died>(&died);
    to.departs(&leave);
    to.leaves(&leave);
}

} // namespace cm::map::world
