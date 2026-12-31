// SPDX-License-Identifier: MIT
#include "map/world/Shots.h"

#include "game/spells/Attributes.h"
#include "map/world/Book.h"
#include "map/world/Casts.h"
#include "map/world/Death.h"
#include "map/world/Fighting.h"
#include "map/world/Happenings.h"
#include "map/world/Moves.h"
#include "map/world/Recoveries.h"
#include "map/world/Shared.h"
#include "map/world/Sight.h"
#include "map/world/Situation.h"
#include "map/world/Stats.h"
#include "map/world/Subjects.h"
#include "map/world/Travel.h"

#include <algorithm>
#include <chrono>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace cm::map::world
{

using client::Opcode;
using spells::CastResult;
using spells::Refusal;
using std::chrono::milliseconds;
using namespace std::chrono_literals;

namespace
{

constexpr auto again_in = 500ms; // measured, in the three versions: 2.0 refusals a second

struct Shots // of who shot once on this map: the time of its weapon goes on when it stops
{
    std::optional<Shooting> what;
    std::optional<Cast> aimed;
    Clock::time_point ready{}; // the time of the weapon is over
    Clock::time_point tried{}; // the next time it is
    milliseconds time{};
    std::uint64_t deadline = 0; // of the next try
};

struct OfWands // of the map
{
    struct One
    {
        gamedata::Spell const* row = nullptr;
        gamedata::Spell spell;
    };
    std::map<std::pair<std::uint32_t, std::uint8_t>, One> all;
};

Shots* shots_of(MapCopy& m, entt::entity who)
{
    return m.registry().try_get<Shots>(who);
}

milliseconds time_of_shot(MapCopy const& m, entt::entity who)
{
    auto const* const stats = stats_of(m, who);
    return milliseconds{stats == nullptr ? 0U : stats->attacks[cm::stats::attack::ranged].time_ms};
}

// A wand.
bool ends_with_a_step(gamedata::Spell const& spell) noexcept
{
    return (spell.channel_interrupt_flags & spells::aura_interrupt::moving) != 0;
}

void tell_it_is_over(MapCopy& m, entt::entity who)
{
    auto to = client::since(link::Expansion::wotlk) ? watchers(m, who, true) : std::vector{m.registry().get<Client>(who).session};
    m.send(std::move(to), Opcode::SMSG_CANCEL_AUTO_REPEAT, client::write_cancel_auto_repeat(m.ref(who).guid));
}

void look(MapCopy& m, entt::entity who, Deadline const& deadline);

void arm(MapCopy& m, entt::entity who, Shots& its, Clock::time_point at)
{
    its.tried = at;
    its.deadline = m.later(at, who, &look);
}

enum class Said : std::uint8_t
{
    nothing, // but that there is nothing to report
    once,
    and_over,
};
Said said_of(CastResult why, bool asked) noexcept
{
    switch (why)
    {
    case CastResult::not_ready:
    case CastResult::spell_in_progress: return Said::nothing;
    case CastResult::line_of_sight: return asked ? Said::once : Said::nothing;
    case CastResult::unit_not_infront:
    case CastResult::prevented_by_mechanic:
    case CastResult::stunned:
    case CastResult::pacified:
    case CastResult::silenced:
    case CastResult::fleeing:
    case CastResult::confused: return Said::once;
    default: return Said::and_over;
    }
}

// Its request is named until something answered it. The client of 2.4.3 is told 0 even then.
std::uint8_t count_of(Shooting const& what) noexcept
{
    return what.asked && client::since(link::Expansion::wotlk) ? what.count : std::uint8_t{0};
}

Cast cast_of(MapCopy const& m, entt::entity who, Shooting const& what, std::uint32_t ms)
{
    Cast out{.spell = what.spell, .count = count_of(what), .targets = {}, .on = what.on, .item = {}, .since = m.now(), .until = m.now() + milliseconds{ms}, .from = footing(m, who)};
    out.targets.mask = client::target_flag::unit;
    out.targets.object = what.on.guid;
    out.repeats = !what.asked;
    return out;
}

// True: it goes, or will. False: not this time, or never.
bool shoot(MapCopy& m, entt::entity who, Shots& its, gamedata::Spell const& spell, entt::entity on);

// What it aimed at is reached, if all is still well.
void aimed(MapCopy& m, entt::entity who, Deadline const& deadline)
{
    auto* const its = shots_of(m, who);
    if (its == nullptr || !its->aimed || its->aimed->deadline != deadline.number)
        return;
    auto const cast = *std::exchange(its->aimed, std::nullopt);
    auto const* const spell = spell_of(m, cast.spell);
    if (spell == nullptr)
        return;
    auto const on = m.find(cast.on);
    auto why = Refusal{CastResult::bad_targets};
    if (on != entt::null)
    {
        Situation now{m, who, *spell, on, cast.targets};
        now.request.finishing = true;
        now.request.cast_ms = static_cast<std::uint32_t>(std::chrono::duration_cast<milliseconds>(cast.until - cast.since).count());
        why = refusal(m, who, *spell, now, on, {});
    }
    if (!why)
    {
        finish(m, who, cast, as_shot_by(m, who, *spell), false);
        cooldowns_of(m, who).clear(cast.spell); // it is counted here, from when it began
        return;
    }
    tell_failed(m, who, cast, why, Failed::at_its_end);
    if (said_of(why.result, true) == Said::and_over)
        stop_shooting(m, who);
    else if (its->what)
        arm(m, who, *its, its->ready = std::max(m.now(), cast.since + again_in));
}

bool shoot(MapCopy& m, entt::entity who, Shots& its, gamedata::Spell const& spell, entt::entity on)
{
    auto& what = *its.what;
    auto const refuse_it = [&](Refusal const& why) {
        refuse(m, who, what.spell, count_of(what), why);
        what.asked = false;
    };
    Situation now{m, who, spell, on, cast_of(m, who, what, 0).targets};
    bool const moves = now.state.moving && !is_landing(m, who);
    if (moves && ends_with_a_step(spell))
    {
        if (what.asked)
            refuse_it({CastResult::moving});
        stop_shooting(m, who);
        return false;
    }
    if (moves || its.ready > m.now() || is_casting(m, who))
        return refuse_it({CastResult::dont_report}), false;
    auto const ms = spells::cast_time(magic(m)->spells, spell, now.caster);
    now.request.cast_ms = ms;
    if (auto const why = refusal(m, who, spell, now, on, {}))
    {
        auto const said = said_of(why.result, what.asked);
        bool const told = said == Said::and_over || (said == Said::once && !what.explained);
        what.explained = what.explained || told;
        refuse_it(told ? why : Refusal{CastResult::dont_report});
        if (said == Said::and_over)
            stop_shooting(m, who);
        return false;
    }
    if ((spell.attributes_ex_b & spells::attribute_ex_b::no_action) == 0)
        end_by_an_action(m, who, spell, spells::aura_interrupt::action);
    auto cast = cast_of(m, who, what, ms);
    what.asked = what.explained = false;
    its.ready = its.tried + its.time; // not from this turn, that may be late
    if (ms == 0)
    {
        bool const gone = finish(m, who, cast, as_shot_by(m, who, spell), true);
        cooldowns_of(m, who).clear(cast.spell);
        return gone;
    }
    tell_start(m, watchers(m, who, true), who, cast, spell, ms);
    cast.deadline = m.later(cast.until, who, &aimed);
    its.aimed = std::move(cast);
    return true;
}

// It is time to try. It may do anything: end the duel, stop.
void try_it(MapCopy& m, entt::entity who)
{
    auto* its = shots_of(m, who);
    if (its == nullptr || !its->what)
        return;
    auto const on = m.find(its->what->on);
    auto const* const spell = spell_of(m, its->what->spell);
    bool const there = on != entt::null && m.registry().all_of<Player>(on) && life_of(m, on) == Life::alive && may_strike(m, who, on);
    if (spell == nullptr || (!there && !its->what->asked)) // when it is asked, the checks say why
    {
        stop_shooting(m, who);
        return;
    }
    auto const number = its->deadline;
    bool const gone = shoot(m, who, *its, *spell, on);
    its = shots_of(m, who);
    if (its != nullptr && its->what && its->deadline == number)
        arm(m, who, *its, gone ? its->ready : its->tried + again_in);
}

void look(MapCopy& m, entt::entity who, Deadline const& deadline)
{
    if (auto const* const its = shots_of(m, who); its != nullptr && its->deadline == deadline.number)
        try_it(m, who);
}

// What it aims is no more. A wand's is over with it.
void cut(MapCopy& m, entt::entity who, CastResult why)
{
    auto* const its = shots_of(m, who);
    if (its == nullptr || !its->aimed)
        return;
    auto const cast = *std::exchange(its->aimed, std::nullopt);
    tell_failed(m, who, cast, {why}, Failed::stopped);
    its->ready = std::min(its->ready, cast.since + again_in);
    if (auto const* const spell = spell_of(m, cast.spell); its->what && (spell == nullptr || ends_with_a_step(*spell)))
        stop_shooting(m, who);
    else if (its->what)
        arm(m, who, *its, std::max(its->ready, m.now()));
}

void look_at_their_steps(MapCopy& m)
{
    std::vector<entt::entity> stepped;
    for (auto&& [who, its] : m.registry().view<Shots>().each())
        if (its.aimed)
            if (auto const here = footing(m, who); here.x != its.aimed->from.x || here.y != its.aimed->from.y || here.z != its.aimed->from.z)
                stepped.push_back(who);
    for (auto const who : stepped)
        cut(m, who, CastResult::interrupted);
}

void on_cancel(MapCopy& m, entt::entity who, Packet const& /*empty*/)
{
    auto* const its = shots_of(m, who);
    if (its != nullptr)
    {
        its->what.reset();
        its->deadline = 0;
    }
    if (client::since(link::Expansion::wotlk)) // the others say it by themselves, and would ask again if they were told
        tell_it_is_over(m, who);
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

// One that comes to see it while it aims.
void seen(MapCopy const& m, entt::entity viewer, entt::entity what)
{
    auto const* const its = m.registry().try_get<Shots>(what);
    auto const* const spell = its == nullptr || !its->aimed || its->aimed->until <= m.now() ? nullptr : spell_of(m, its->aimed->spell);
    if (spell != nullptr && client::before(link::Expansion::wotlk)) // the bar of 3.3.5a is for casts that last
        tell_start(m, {m.registry().get<Client>(viewer).session}, what, *its->aimed, *spell,
            static_cast<std::uint32_t>(std::chrono::duration_cast<milliseconds>(its->aimed->until - m.now()).count()));
}

} // namespace

bool ask_to_shoot(MapCopy& m, entt::entity who, gamedata::Spell const& spell, client::CastRequest const& request, entt::entity on)
{
    auto& its = m.registry().get_or_emplace<Shots>(who, Shots{.what = {}, .aimed = {}, .ready = m.now()});
    its.what = Shooting{.spell = spell.id, .on = on == entt::null ? EntityRef{} : m.ref(on), .count = request.count};
    its.time = time_of_shot(m, who);
    if (auto const* const held = m.registry().try_get<Cast>(who); held != nullptr && held->channels)
        if (auto const* const channel = spell_of(m, held->spell); channel == nullptr || spells::cuts_channel(spell, *channel))
            end_channel(m, who);
    // What it aims already goes first.
    if (its.aimed)
        arm(m, who, its, its.ready);
    else
    {
        its.tried = m.now();
        its.deadline = 0;
        try_it(m, who);
    }
    return shooting_of(m, who) != nullptr;
}

bool stop_shooting(MapCopy& m, entt::entity who)
{
    auto* const its = shots_of(m, who);
    if (its == nullptr || (!its->what && !its->aimed))
        return false;
    its->what.reset();
    its->deadline = 0;
    if (its->aimed)
    {
        auto const cast = *std::exchange(its->aimed, std::nullopt);
        its->ready = std::min(its->ready, cast.since + again_in);
        tell_failed(m, who, cast, {CastResult::interrupted}, Failed::stopped);
    }
    tell_it_is_over(m, who);
    return true;
}

Shooting const* shooting_of(MapCopy const& m, entt::entity who)
{
    auto const* const its = m.registry().try_get<Shots>(who);
    return its == nullptr || !its->what ? nullptr : &*its->what;
}

bool is_aiming(MapCopy const& m, entt::entity who)
{
    auto const* const its = m.registry().try_get<Shots>(who);
    return its != nullptr && its->aimed.has_value();
}

void shots_give_way(MapCopy& m, entt::entity who)
{
    auto const* const its = shots_of(m, who);
    if (its == nullptr)
        return;
    auto const* const spell = its->what ? spell_of(m, its->what->spell) : its->aimed ? spell_of(m, its->aimed->spell) : nullptr;
    if (spell != nullptr && ends_with_a_step(*spell))
        stop_shooting(m, who);
    else
        cut(m, who, CastResult::dont_report);
}

bool give_up_the_shot(MapCopy& m, entt::entity who, std::uint32_t spell)
{
    auto const* const its = shots_of(m, who);
    if (its == nullptr || !its->aimed || its->aimed->spell != spell)
        return false;
    cut(m, who, CastResult::interrupted);
    return true;
}

void put_back_the_shot(MapCopy& m, entt::entity who)
{
    auto* const its = shots_of(m, who);
    auto const* const spell = its == nullptr || !its->aimed ? nullptr : spell_of(m, its->aimed->spell);
    if (spell == nullptr || (spell->interrupt_flags & spells::interrupt::pushed_back) == 0)
        return;
    if (auto const more = put_back(m, who, *its->aimed); more != Clock::duration{})
        its->aimed->deadline = m.later(its->aimed->until, who, &aimed);
}

void shot_time_changed(MapCopy& m, entt::entity who)
{
    auto* const its = shots_of(m, who);
    if (its == nullptr)
        return;
    auto const time = time_of_shot(m, who);
    if (time == its->time)
        return;
    bool const waits_for_it = its->tried == its->ready;
    if (its->ready > m.now())
        its->ready = std::max(its->ready + (time - its->time), m.now());
    its->time = time;
    if (its->what && its->deadline != 0 && waits_for_it)
        arm(m, who, *its, its->ready);
}

gamedata::Spell const& of_schools(MapCopy& m, gamedata::Spell const& spell, std::uint8_t schools)
{
    if (spells::schools_of(spell) == schools)
        return spell;
    auto& one = m.registry().ctx().emplace<OfWands>().all[{spell.id, schools}];
    auto const* const row = spell_of(m, spell.id);
    if (one.row != row) // the tables were read again
    {
        one = {.row = row, .spell = spell};
        one.spell.school = 0;
        one.spell.school_mask = schools;
    }
    return one.spell;
}

gamedata::Spell const& as_shot_by(MapCopy& m, entt::entity who, gamedata::Spell const& spell)
{
    constexpr std::uint8_t with_a_weapon = 3; // Spell::defense_type: an arrow is of the school of its spell
    if (spell.defense_type == with_a_weapon)
        return spell;
    return of_schools(m, spell, static_cast<std::uint8_t>(1U << std::min<std::uint8_t>(armed(m, who).hands[cm::stats::attack::ranged].school, 6)));
}

void shots(Subjects& to)
{
    to.packet(Opcode::CMSG_CANCEL_AUTO_REPEAT_SPELL, &on_cancel);
    to.hears<Died>(&died);
    to.departs(&leave);
    to.leaves(&leave);
    to.seen(&seen);
    to.step(Step::act, &look_at_their_steps);
}

} // namespace cm::map::world
