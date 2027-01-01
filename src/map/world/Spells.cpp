// SPDX-License-Identifier: MIT
#include "map/world/Spells.h"

#include "game/spells/Attributes.h"
#include "game/spells/Targets.h"
#include "map/world/Book.h"
#include "map/world/Casts.h"
#include "map/world/Death.h"
#include "map/world/Items.h"
#include "map/world/Recoveries.h"
#include "map/world/Shared.h"
#include "map/world/Shots.h"
#include "map/world/Sight.h"
#include "map/world/Situation.h"
#include "map/world/Swings.h"
#include "map/world/Travel.h"
#include "map/world/Undone.h"

#include <utility>

namespace cm::map::world
{

using client::Opcode;
using link::Expansion;
using spells::CastResult;
using std::chrono::milliseconds;

namespace
{

// What it does to the swings of who asked for it. The spells that begin an attack do nothing here: its client asks for it by itself, and the official servers
// wait until it does. Those that end it always say so, whether or not it was attacking.
void after_its_cast(MapCopy& m, entt::entity who, gamedata::Spell const& spell, bool at_once)
{
    swings_after_cast(m, who, spell, at_once);
    if ((spell.attributes & spells::attribute::ends_attack) != 0)
        cancel_attack(m, who);
}

void cast_over(MapCopy& m, entt::entity who, Deadline const& deadline)
{
    auto const* const at = m.registry().try_get<Cast>(who);
    if (at == nullptr || at->channels || at->deadline != deadline.number)
        return;
    auto cast = *at;
    m.registry().remove<Cast>(who);
    auto const* const spell = spell_of(m, cast.spell);
    if (spell == nullptr) // the tables were changed meanwhile
        return tell_failed(m, who, cast, {CastResult::interrupted}, Failed::stopped);
    auto const on = cast.on ? m.find(cast.on) : entt::null;
    if (cast.on && on == entt::null)
        return fail_at_its_end(m, who, cast, {CastResult::bad_targets});
    Situation now{m, who, *spell, on, cast.targets};
    auto const here = footing(m, who);
    now.state.moving = now.state.moving || here.x != cast.from.x || here.y != cast.from.y || here.z != cast.from.z;
    now.request.finishing = true;
    now.request.cast_ms = static_cast<std::uint32_t>(std::chrono::duration_cast<milliseconds>(cast.until - cast.since).count());
    if (auto const refused = refusal(m, who, *spell, now, on, cast.item))
        return fail_at_its_end(m, who, cast, refused);
    if (finish(m, who, cast, *spell, false))
        after_its_cast(m, who, *spell, false);
}

// --- One that goes with the next swing ---

Cast swung(MapCopy const& m, entt::entity who, entt::entity on, NextSwing const& its)
{
    Cast out{.spell = its.spell, .count = its.count, .targets = {}, .on = {}, .item = {}, .since = m.now(), .until = m.now(), .from = footing(m, who)};
    if (on == entt::null)
        return out;
    out.on = m.ref(on);
    out.targets.mask = client::target_flag::unit;
    out.targets.object = out.on.guid;
    return out;
}
bool goes_with_the_swing(MapCopy& m, entt::entity who, entt::entity on, NextSwing const& its)
{
    auto const* const spell = spell_of(m, its.spell);
    auto const cast = swung(m, who, on, its);
    if (spell == nullptr)
        return false;
    Situation now{m, who, *spell, on, cast.targets};
    now.request.finishing = true;
    if (auto const refused = refusal(m, who, *spell, now, on, {}))
        return fail_at_its_end(m, who, cast, refused), false;
    return finish(m, who, cast, *spell, false);
}
void does_not_go(MapCopy& m, entt::entity who, NextSwing const& its)
{
    tell_failed(m, who, swung(m, who, entt::null, its), {CastResult::interrupted}, Failed::stopped);
}

// --- What its client asks ---

void on_cast(MapCopy& m, entt::entity who, Packet const& packet)
{
    if (auto const request = client::read_cast_spell(packet.body))
        cast(m, who, *request);
}

void on_cancel_cast(MapCopy& m, entt::entity who, Packet const& packet)
{
    auto const asked = client::read_cancel_cast(packet.body);
    auto const* const cast = m.registry().try_get<Cast>(who);
    if (asked && cast != nullptr && !cast->channels && cast->spell == asked->spell)
        stop_casting(m, who, CastResult::interrupted);
    else if (asked && !give_up_the_shot(m, who, asked->spell))
        give_up_the_swing(m, who, asked->spell);
}

// Those who cast and took a step.
void look_at_their_steps(MapCopy& m)
{
    std::vector<entt::entity> stopped;
    for (auto&& [who, cast] : m.registry().view<Cast>().each())
    {
        auto const here = footing(m, who);
        auto const* const spell = spell_of(m, cast.spell);
        if (spell == nullptr || (here.x == cast.from.x && here.y == cast.from.y && here.z == cast.from.z))
            continue;
        if (cast.channels ? (spell->channel_interrupt_flags & spells::aura_interrupt::moving) != 0
                          : (spell->interrupt_flags & spells::interrupt::moving) != 0)
            stopped.push_back(who);
    }
    for (auto const who : stopped)
        stop_casting(m, who, CastResult::interrupted);
}

// --- With its player ---

// One that comes to see it while it casts.
void seen(MapCopy const& m, entt::entity viewer, entt::entity what)
{
    auto const* const cast = m.registry().try_get<Cast>(what);
    auto const* const spell = cast == nullptr ? nullptr : spell_of(m, cast->spell);
    if (spell == nullptr || cast->until <= m.now())
        return;
    auto const ms = [](Clock::duration time) { return static_cast<std::uint32_t>(std::chrono::duration_cast<milliseconds>(time).count()); };
    auto const left = ms(cast->until - m.now());
    if (client::since(Expansion::wotlk))
    {
        if (auto const body = client::write_resume_cast_bar(m.ref(what).guid, cast->on.guid, cast->spell, left, ms(cast->until - cast->since)))
            m.send(viewer, Opcode::SMSG_RESUME_CAST_BAR, *body);
    }
    else if (!cast->channels) // a channel is in its fields
        tell_start(m, {m.registry().get<Client>(viewer).session}, what, *cast, *spell, left);
}

} // namespace

bool cast(MapCopy& m, entt::entity who, client::CastRequest const& request, std::optional<ByItem> const& item)
{
    auto& r = m.registry();
    auto const* const spell = spell_of(m, request.spell);
    if (spell == nullptr)
        return refuse(m, who, request.spell, request.count, {magic(m) == nullptr ? CastResult::spell_unavailable : CastResult::not_known}), false;
    bool const raises = raises_the_dead(*spell);
    auto const units = client::target_flag::unit | (raises ? client::target_flag::friend_corpse | client::target_flag::enemy_corpse : 0U);
    bool const names_a_unit = (request.targets.mask & units) != 0 && request.targets.object != 0;
    auto on = names_a_unit ? m.find(request.targets.object) : entt::null;
    if (on != entt::null && !r.all_of<Player>(on) && (!raises || body_of(m, request.targets.object) == entt::null))
        on = entt::null; // a corpse, for a spell that has nothing to do with one; or bones
    if (names_a_unit && on == entt::null)
        return refuse(m, who, request.spell, request.count, {CastResult::bad_targets}), false;
    // What needs no unit is for who casts, whomever its client names.
    if (!raises && spells::target_needed(*spell).where != spells::Where::target)
        on = entt::null;
    bool const on_unit = on != entt::null && on != who;
    if ((item || knows(m, who, spell->id)) && !spells::is_passive(*spell))
        if (auto const why = not_done_here(*spell, m.shared().version, on_unit, items_known(m.shared()), m.shared().tables.get()); !why.empty())
        {
            say_undone(m, *spell, why);
            m.send(who, Opcode::SMSG_CAST_RESULT, client::write_cast_refused(request.spell, request.count, {CastResult::spell_unavailable}));
            return false;
        }
    if (spells::is_auto_repeat(*spell))
        return ask_to_shoot(m, who, *spell, request, on);
    Situation now{m, who, *spell, on, request.targets};
    auto const& data = magic(m)->spells;
    auto const ms = spells::cast_time(data, *spell, now.caster);
    now.request.cast_ms = ms;
    if (is_landing(m, who))
        now.state.moving = false; // its client is not there yet
    if (auto const refused = refusal(m, who, *spell, now, on, item))
        return refuse(m, who, request.spell, request.count, refused), false;
    // One that goes beside another is done at once: it takes the place of none.
    if (now.state.casting && (ms != 0 || spells::is_channelled(*spell)))
        return refuse(m, who, request.spell, request.count, {CastResult::spell_in_progress}), false;

    auto const recovery = spells::recovery(data, *spell, now.caster, item ? item->recovery : spells::ItemRecovery{});
    if (item)
        end_by_an_action(m, who, *spell, spells::aura_interrupt::use_of_item);
    if ((spell->attributes_ex_b & spells::attribute_ex_b::no_action) == 0)
        end_by_an_action(m, who, *spell, spells::aura_interrupt::action);
    if (spells::is_next_swing(*spell))
    {
        cooldowns_of(m, who).start(spell->id, 0, {.global_category = recovery.global_category, .global_ms = recovery.global_ms}, time_of(m.now()));
        // The one it takes the place of is told of before.
        give_up_the_swing(m, who, waiting_for_the_swing(m, who) == nullptr ? 0 : waiting_for_the_swing(m, who)->spell);
        tell_start(m, watchers(m, who, true), who, {.spell = spell->id, .count = request.count, .targets = request.targets, .on = {}, .item = {}, .since = {}, .until = {}, .from = {}}, *spell, 0);
        wait_for_the_swing(m, who, {.spell = spell->id, .count = request.count, .strike = &goes_with_the_swing, .lost = &does_not_go});
        return true;
    }
    if (auto const* const held = r.try_get<Cast>(who); held != nullptr && held->channels)
        if (auto const* const channel = spell_of(m, held->spell); channel == nullptr || ms != 0 || spells::cuts_channel(*spell, *channel))
            end_channel(m, who);
    if ((spell->attributes_ex_d & spells::attribute_ex_d::while_casting) == 0)
        shots_give_way(m, who);

    Cast begun{.spell = spell->id, .count = request.count, .targets = request.targets, .on = on == entt::null ? EntityRef{} : m.ref(on), .item = item,
        .since = m.now(), .until = m.now() + milliseconds{ms}, .from = footing(m, who)};
    cooldowns_of(m, who).start(
        spell->id, item ? item->kind : 0, {.global_category = recovery.global_category, .global_ms = recovery.global_ms}, time_of(m.now()));
    if (ms == 0)
    {
        if (!finish(m, who, begun, *spell, true))
            return false;
        after_its_cast(m, who, *spell, true);
        return true;
    }
    tell_start(m, watchers(m, who, true), who, begun, *spell, ms);
    begun.deadline = m.later(begun.until, who, &cast_over);
    r.emplace_or_replace<Cast>(who, std::move(begun));
    return true;
}

bool is_casting(MapCopy const& m, entt::entity who)
{
    return m.registry().all_of<Cast>(who);
}

bool stop_casting(MapCopy& m, entt::entity who, CastResult why)
{
    auto const* const at = m.registry().try_get<Cast>(who);
    if (at == nullptr)
        return false;
    if (at->channels)
    {
        end_channel(m, who);
        return true;
    }
    auto const cast = *at;
    m.registry().remove<Cast>(who);
    give_back_global(m, who, cast.spell);
    tell_failed(m, who, cast, {why}, Failed::stopped);
    return true;
}

void push_back(MapCopy& m, entt::entity who)
{
    auto* const cast = m.registry().try_get<Cast>(who);
    auto const* const spell = cast == nullptr ? nullptr : spell_of(m, cast->spell);
    if (spell == nullptr)
        return put_back_the_shot(m, who);
    if (cast->channels)
        return push_channel_back(m, who);
    if ((spell->interrupt_flags & spells::interrupt::pushed_back) != 0 && put_back(m, who, *cast) != Clock::duration{})
        cast->deadline = m.later(cast->until, who, &cast_over);
}

void spells(Subjects& to)
{
    to.packet(Opcode::CMSG_CAST_SPELL, &on_cast);
    to.packet(Opcode::CMSG_CANCEL_CAST, &on_cancel_cast);
    to.departs([](MapCopy& m, entt::entity who) { stop_casting(m, who, CastResult::interrupted); });
    to.seen(&seen);
    to.step(Step::act, &look_at_their_steps);
}

} // namespace cm::map::world
