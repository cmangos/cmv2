// SPDX-License-Identifier: MIT
#include "map/world/Casts.h"

#include "game/spells/Attributes.h"
#include "map/world/AuraRules.h"
#include "map/world/Blows.h"
#include "map/world/Book.h"
#include "map/world/Charges.h"
#include "map/world/ComboPoints.h"
#include "map/world/Effects.h"
#include "map/world/Fighting.h"
#include "map/world/Ground.h"
#include "map/world/Happenings.h"
#include "map/world/Items.h"
#include "map/world/Reaching.h"
#include "map/world/Recoveries.h"
#include "map/world/Resisting.h"
#include "map/world/Runes.h"
#include "map/world/Shared.h"
#include "map/world/Sight.h"
#include "map/world/Situation.h"
#include "map/world/SpellDamage.h"
#include "map/world/Stats.h"

#include <utility>

namespace cm::map::world
{

using client::Opcode;
using link::Expansion;
using spells::CastResult;
using spells::Refusal;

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

void act_late(MapCopy& m, entt::entity who, Cast const& cast, gamedata::Spell const& spell)
{
    if (!cast.triggered && (spell.attributes_ex_b & spells::attribute_ex_b::no_action) == 0)
        end_by_an_action(m, who, spell, spells::aura_interrupt::late_action);
}

// What comes with it (Companions.h), on the same one.
void cast_companions(MapCopy& m, entt::entity who, gamedata::Spell const& spell, entt::entity on, bool before)
{
    using When = spells::Companion::When;
    for (auto const& one : magic(m)->companions.of(spell.id))
        if ((one.when == When::before) == before && (one.when != When::on_itself || on == who))
            cast_by_a_spell(m, who, one.spell, on);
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

void tell_failed(MapCopy const& m, entt::entity who, Cast const& cast, Refusal const& why, Failed how)
{
    auto const guid = m.ref(who).guid;
    if (how == Failed::stopped)
        m.send(watchers(m, who, true), Opcode::SMSG_SPELL_FAILURE, client::write_spell_failure(guid, cast.spell, cast.count, why.result));
    refuse(m, who, cast.spell, cast.count, why);
    m.send(watchers(m, who, true), Opcode::SMSG_SPELL_FAILED_OTHER, client::write_spell_failed_other(guid, cast.spell, cast.count, why.result));
}

void refuse(MapCopy const& m, entt::entity who, std::uint32_t spell, std::uint8_t count, Refusal const& why)
{
    auto const* const its = spell_of(m, spell);
    bool const quiet = its != nullptr && (its->attributes_ex_b & spells::attribute_ex_b::quiet_failure) != 0; // it is told all the same: it waits for an answer
    m.send(who, Opcode::SMSG_CAST_RESULT, client::write_cast_refused(spell, count, quiet ? Refusal{CastResult::dont_report} : why));
}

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
    if (!missed)
        cast_companions(m, who, spell, on_unit ? on : who, true);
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
    if (!missed)
        cast_companions(m, who, spell, on_unit ? on : who, false);
    if (reaching.ground != 0)
        lay(m, {.spell = spell, .caster = who, .effects = reaching.ground, .at = reaching.where, .since_ms = go.server_ms, .how = caster});
    if (spells::has_effect(spell, spell_effect::teleport))
        go_home(m, who); // last: it may be elsewhere then
    return true;
}

} // namespace cm::map::world
