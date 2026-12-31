// SPDX-License-Identifier: MIT
#include "map/world/Spells.h"

#include "game/spells/Attributes.h"
#include "game/spells/Enemies.h"
#include "map/world/Aboard.h"
#include "map/world/AuraRules.h"
#include "map/world/Auras.h"
#include "map/world/Blows.h"
#include "map/world/Bodies.h"
#include "map/world/Book.h"
#include "map/world/Casts.h"
#include "map/world/Charges.h"
#include "map/world/ComboPoints.h"
#include "map/world/Death.h"
#include "map/world/Duels.h"
#include "map/world/Effects.h"
#include "map/world/Fighting.h"
#include "map/world/Ground.h"
#include "map/world/Happenings.h"
#include "map/world/Immunities.h"
#include "map/world/Items.h"
#include "map/world/Reaching.h"
#include "map/world/Recoveries.h"
#include "map/world/Resisting.h"
#include "map/world/Runes.h"
#include "map/world/Shared.h"
#include "map/world/Shots.h"
#include "map/world/Sight.h"
#include "map/world/Situation.h"
#include "map/world/SpellDamage.h"
#include "map/world/SpellModifiers.h"
#include "map/world/Stats.h"
#include "map/world/Swings.h"
#include "map/world/Talents.h"
#include "map/world/Travel.h"
#include "map/world/Undone.h"
#include "map/world/WeaponBlows.h"

#include <algorithm>
#include <array>
#include <format>
#include <utility>

namespace cm::map::world
{

using client::Field;
using client::Opcode;
using link::Expansion;
using spells::CastResult;
using spells::Refusal;
using std::chrono::milliseconds;

namespace
{

constexpr std::uint32_t by_the_world = client::cast_flag::quiet | client::cast_flag::triggered;

struct CastNumbers // of the map: FromCast::number
{
    std::uint32_t last = 0;
};

// Told by the spell alone (3.x, 519 of them, never mixed): through walls, it is `triggered` as well.
std::uint32_t set_off_flags(gamedata::Spell const& spell)
{
    return client::cast_flag::quiet | client::cast_flag::no_start |
           ((spell.attributes_ex_b & spells::attribute_ex_b::through_walls) != 0 ? client::cast_flag::triggered : 0U);
}

} // namespace

Refusal refusal(MapCopy const& m, entt::entity who, gamedata::Spell const& spell, Situation& now, entt::entity on, std::optional<ByItem> const& item)
{
    now.request.now = time_of(m.now());
    if (item)
    {
        now.state.known = true;
        now.request.item = item->kind;
        now.request.item_recovery = item->recovery;
    }
    if (auto const refused = spells::check(magic(m)->spells, spell, now.caster, now.state, cooldowns_of(m, who), now.request))
        return refused;
    bool const on_unit = now.target && on != who;
    auto const reach = spells::reach_of(spell, on_unit);
    if (auto const why = immunity_refusal(m, who, on_unit ? on : who, spell, on_unit ? reach.target : reach.caster, on_unit && now.target->aimed.attackable);
        why != CastResult::none)
        return {why};
    if (spells::has_effect(spell, spell_effect::teleport) && !has_a_home(m, who))
        return {CastResult::bad_targets};
    if (!now.request.place_distance && spells::aims_at_a_place(spell))
        return {CastResult::bad_targets};
    if (raises_the_dead(spell) && (!now.target || now.target->aimed.alive || !now.target->aimed.helpable))
        return {now.target && now.target->aimed.alive ? CastResult::target_not_dead : CastResult::bad_targets};
    if (item)
        if (auto const why = why_not_used(m, who, on_unit ? on : who, spell, *item); why != CastResult::none)
            return {why};
    if (spells::has_effect(spell, spell_effect::duel))
        if (auto const why = duel_refusal(m, who, on); why != CastResult::none)
            return {why};
    if (on_unit && !now.target->aimed.attackable)
        for (std::size_t i = 0; i < 3; ++i)
            if (spell.effect.at(i) == spell_effect::damage && (reach.target >> i & 1U) != 0)
                return {CastResult::bad_targets};
    if (auto const why = glyph_refusal(m, who, spell, item ? item->socket : 0))
        return why;
    for (std::size_t i = 0; i < 3; ++i)
        if (spell.effect.at(i) == spell_effect::set_of_talents && spells::amount(spell, i, now.caster).at(0) > sets_of_talents(m, who))
            return {CastResult::spell_unavailable};
    // On whom its client names, the checks looked at it. What is for who casts names nobody.
    if (!now.target && (spell.attributes_ex_d & spells::attribute_ex_d::never_bounces) == 0 && has_a_better(m, who, spell, m.ref(who).guid))
        return {CastResult::aura_bounced};
    return {};
}

namespace
{

client::CastHead head_of(MapCopy const& m, entt::entity who, Cast const& cast, std::uint32_t flags)
{
    auto const guid = m.ref(who).guid;
    if (cast.item && client::since(Expansion::wotlk))
        flags |= client::cast_flag::by_item;
    return {.source = cast.item ? cast.item->guid : guid, .caster = guid, .spell = cast.spell, .count = cast.count, .flags = flags};
}

// 3.3.5a: its client begins no global cooldown when it hears of the spell, it did when it asked. The official servers do not say so of
// those of one second: a rogue's, a cat's.
std::uint32_t recovery_flag(Cast const& cast, gamedata::Spell const& spell)
{
    constexpr std::uint32_t one_second = 1000;
    return client::since(Expansion::wotlk) && !cast.repeats && spell.start_recovery_time != one_second ? client::cast_flag::no_global : 0U;
}

} // namespace

void tell_start(MapCopy const& m, std::vector<std::uint64_t> to, entt::entity who, Cast const& cast, gamedata::Spell const& spell, std::uint32_t ms)
{
    client::SpellStart start;
    start.head = head_of(m, who, cast, client::cast_flag::start | (cast.triggered ? by_the_world : recovery_flag(cast, spell)));
    start.cast_ms = ms;
    start.targets = cast.targets;
    if (!cast.triggered)
        start.ammunition = what_it_shoots(m, who, spell);
    if (auto const body = client::write_spell_start(start))
        m.send(std::move(to), Opcode::SMSG_SPELL_START, *body);
}

// --- Its end ---

void tell_failed(MapCopy const& m, entt::entity who, Cast const& cast, Refusal const& why, Failed how)
{
    auto const guid = m.ref(who).guid;
    if (how == Failed::stopped)
        m.send(watchers(m, who, true), Opcode::SMSG_SPELL_FAILURE, client::write_spell_failure(guid, cast.spell, cast.count, why.result));
    refuse(m, who, cast.spell, cast.count, why);
    m.send(watchers(m, who, true), Opcode::SMSG_SPELL_FAILED_OTHER, client::write_spell_failed_other(guid, cast.spell, cast.count, why.result));
}

namespace
{

// What did not happen gives it back: so does its client, whatever it is told of its failure.
void give_back_global(MapCopy& m, entt::entity who, std::uint32_t spell)
{
    if (auto const* const its = spell_of(m, spell))
        cooldowns_of(m, who).clear_global(its->start_recovery_category);
}

void fail_at_its_end(MapCopy& m, entt::entity who, Cast const& cast, Refusal const& why)
{
    give_back_global(m, who, cast.spell);
    tell_failed(m, who, cast, why, Failed::at_its_end);
}

void act_late(MapCopy& m, entt::entity who, Cast const& cast, gamedata::Spell const& spell)
{
    if (!cast.triggered && (spell.attributes_ex_b & spells::attribute_ex_b::no_action) == 0)
        end_by_an_action(m, who, spell, spells::aura_interrupt::late_action);
}

} // namespace

bool finish(MapCopy& m, entt::entity who, Cast const& cast, gamedata::Spell const& spell, bool at_once)
{
    auto const& data = magic(m)->spells;
    auto const on = cast.on ? m.find(cast.on) : entt::null;
    bool const on_unit = on != entt::null && on != who;
    auto const caster = caster_of(m, who, spell);

    client::SpellGo go;
    go.head = head_of(m, who, cast, client::cast_flag::go | (cast.without_a_start ? set_off_flags(spell) : cast.triggered ? by_the_world : recovery_flag(cast, spell)));
    go.server_ms = MapCopy::ms_at(cast.since); // when it was begun; and that of what it lays on the ground
    go.targets = cast.targets;
    if (!cast.triggered)
    {
        go.ammunition = what_it_shoots(m, who, spell); // the last one too
        Deal deal;
        if (cast.item && cast.item->used_up != 0)
            deal.losses.push_back({.item = cast.item->used_up, .count = 1});
        bool const has_all = use_up(m, who, spell, deal);
        if (!has_all || (!deal.losses.empty() && !settle(m, who, deal))) // checked just before: something holds it, a trade
        {
            auto const why = cast.item ? Refusal{CastResult::item_gone} : Refusal{CastResult::reagents, static_cast<std::uint32_t>(spell.reagent.front())};
            if (!at_once)
                return fail_at_its_end(m, who, cast, why), false;
            give_back_global(m, who, cast.spell); // nobody heard of it
            return refuse(m, who, cast.spell, cast.count, why), false;
        }
        if (cast.item && cast.item->charged != 0)
            spend_a_charge_of(m, who, cast.item->charged, cast.item->which);
    }
    spells::Cost paid; // of a power, that may be given back
    if (!cast.item && !cast.triggered && (spell.attributes_ex_f & spells::attribute_ex_f::takes_nothing) == 0)
    {
        auto const cost = spells::cost(data, spell, caster, powers_of(m, who));
        take_runes(m, who, cost.runes, go);
        if (go.runes)
            go.power_left = 0; // the client reads the runes with it alone; the official servers say so, for the runes themselves have no other number
        if (cost.runic_power_won != 0)
            change_power(m, who, 6, cost.runic_power_won);
        if (cost.power == spells::power::health)
            spend_health(m, who, cost.amount);
        else if (cost.power >= 0 && cost.amount != 0)
        {
            pay(m, who, static_cast<std::uint8_t>(cost.power), cost.amount);
            paid = cost;
            if (client::since(Expansion::wotlk)) // which tells its client what is left
                go.power_left = power_now(m, who, static_cast<std::uint8_t>(cost.power));
            if (cost.power == spells::power::mana && (spell.attributes_ex_b & spells::attribute_ex_b::mana_still_comes) == 0)
                spent_mana(m, who);
        }
    }
    FromCast const from{.number = ++m.registry().ctx().emplace<CastNumbers>().last, .cost = paid.amount,
        .sets_off = cast.by_a_proc || (!cast.triggered && (!cast.item || spell.spell_class_mask != spells::ClassMask{}))}; // an item's own sets nothing off
    bool const hostile = on_unit && may_strike(m, who, on) && harms(spell, true);
    auto reaching = all_reached(
        m, {.caster = who, .on = on_unit ? on : entt::null, .spell = spell, .how = caster, .place = aimed_at(m, cast.targets), .triggered = cast.triggered, .amount = cast.amount}, hostile, go);
    for (auto& [one, sent] : reaching.others)
    {
        sent.by_a_proc = cast.by_a_proc;
        sent.from = from;
    }
    bool const missed = reaching.missed;
    if (missed && paid.amount != 0)
        if (auto const back = given_back(m.shared().version, spell, caster, paid.amount); back != 0)
        {
            change_power(m, who, static_cast<std::uint8_t>(paid.power), back);
            if (go.power_left)
                *go.power_left += back;
        }
    if (!cast.triggered)
    {
        auto recovery = spells::recovery(data, spell, caster, cast.item ? cast.item->recovery : spells::ItemRecovery{});
        recovery.global_ms = 0; // it runs since the start
        cooldowns_of(m, who).start(spell.id, cast.item ? cast.item->kind : 0, recovery, time_of(m.now()));
    }

    if ((spell.attributes_ex & spells::attribute_ex::no_threat) == 0 && (spell.attributes_ex_b & spells::attribute_ex_b::no_initial_threat) == 0)
        for (auto const& [one, sent] : reaching.others)
            if (sent.harmful)
                fight(m, who, one); // from its departure on, whatever becomes of it: a blow, when it lands, does it whatever the spell says
    if (spells::is_channelled(spell) && !missed)
        if (auto const lasts = spells::duration(data, spell, caster); lasts && *lasts != 0)
            begin_channel(m, who, cast, *lasts);
    // As the official servers: what it does to who casts is told before the cast, with the channel; what it does to another, after, at the next turn or
    // when its flight is over.
    if (reaching.own != 0)
    {
        auto own = settled(m, {.spell = spell, .caster = who, .on = who, .effects = reaching.own, .how = caster, .amount = cast.amount, .left = reaching.own_left});
        own.by_a_proc = cast.by_a_proc;
        own.from = from;
        own.socket = cast.item ? cast.item->socket : 0;
        land_spell(m, who, who, own);
    }
    if (at_once)
    {
        act_late(m, who, cast, spell);
        if (!cast.without_a_start)
            tell_start(m, watchers(m, who, true), who, cast, spell, 0);
    }
    if (auto const done = cast.by_a_proc ? std::nullopt : client::write_cast_done(spell.id)) // 1.12.1: before the end, else its bar stays
        m.send(who, Opcode::SMSG_CAST_RESULT, *done);
    if (auto const body = client::write_spell_go(go))
        m.send(watchers(m, who, true), Opcode::SMSG_SPELL_GO, *body);
    recovers_after_combat(m, who, cast, spell);
    spend_charges(m, who, cast, spell);
    happened(m, SpellGone{.by = m.ref(who), .on = m.ref(on_unit ? on : who), .spell = spell.id, .harmful = hostile || (!on_unit && !is_helpful(spell)), .by_a_proc = cast.by_a_proc,
                       .from = from});
    if (is_finishing(spell) && !missed)
        lose_combo_points(m, who);
    if (!at_once)
        act_late(m, who, cast, spell);
    send_to_others(m, who, spell, reaching);
    if (auto const along = goes_along(spell); along != 0 && !missed)
        cast_by_a_spell(m, who, along, on_unit ? on : who);
    if (reaching.ground != 0)
        lay(m, {.spell = spell, .caster = who, .effects = reaching.ground, .at = reaching.where, .since_ms = go.server_ms, .how = caster});
    if (spells::has_effect(spell, spell_effect::teleport))
        go_home(m, who); // last: it may be elsewhere then
    return true;
}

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

void refuse(MapCopy const& m, entt::entity who, std::uint32_t spell, std::uint8_t count, Refusal const& why)
{
    auto const* const its = spell_of(m, spell);
    bool const quiet = its != nullptr && (its->attributes_ex_b & spells::attribute_ex_b::quiet_failure) != 0; // it is told all the same: it waits for an answer
    m.send(who, Opcode::SMSG_CAST_RESULT, client::write_cast_refused(spell, count, quiet ? Refusal{CastResult::dont_report} : why));
}

void cast_by_a_spell(MapCopy& m, entt::entity who, std::uint32_t spell, entt::entity on)
{
    auto const* const its = spell_of(m, spell);
    if (its == nullptr || life_of(m, who) != Life::alive)
        return;
    if ((its->attributes_ex_c & spells::attribute_ex_c::off_hand_weapon) != 0 && !armed(m, who).hands[cm::stats::attack::off_hand].held)
        return; // a whirlwind of one weapon
    Cast cast{.spell = spell, .count = 0, .targets = {}, .on = {}, .item = {}, .since = m.now(), .until = m.now(), .from = footing(m, who), .triggered = true};
    if (auto const needed = spells::target_needed(*its); needed.where == spells::Where::target)
    {
        if (needed.side == spells::Side::enemy && !may_strike(m, who, on))
            return;
        cast.on = m.ref(on);
        cast.targets.mask = client::target_flag::unit;
        cast.targets.object = cast.on.guid;
    }
    finish(m, who, cast, *its, true);
}

void cast_by_itself(MapCopy& m, entt::entity who, std::uint32_t spell)
{
    if (auto const* const its = spell_of(m, spell))
        finish(m, who, {.spell = spell, .count = 0, .targets = {}, .on = {}, .item = {}, .since = m.now(), .until = m.now(), .from = footing(m, who),
            .triggered = true}, *its, true);
}

bool cast_by_a_proc(MapCopy& m, entt::entity who, SetOff const& what)
{
    auto const* const spell = spell_of(m, what.spell);
    if (spell == nullptr)
        return false;
    bool const on_unit = what.on != entt::null && what.on != who;
    if (auto const why = not_done_here(*spell, m.shared().version, on_unit, true, m.shared().tables.get()); !why.empty())
    {
        say_undone(m, *spell, "set off by an aura, " + why);
        return false;
    }
    Cast cast{.spell = spell->id, .count = 0, .targets = {}, .on = {}, .item = {}, .since = m.now(), .until = m.now(), .from = footing(m, who), .triggered = true,
        .by_a_proc = true, .without_a_start = !what.starts, .amount = what.amount};
    if (on_unit)
    {
        cast.on = m.ref(what.on);
        cast.targets.mask = client::target_flag::unit;
        cast.targets.object = cast.on.guid;
    }
    return finish(m, who, cast, *spell, true);
}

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
