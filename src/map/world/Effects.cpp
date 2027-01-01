// SPDX-License-Identifier: MIT
#include "map/world/Effects.h"

#include "game/client/packets/Vitals.h"
#include "game/spells/Attributes.h"
#include "game/spells/Targets.h"
#include "map/world/AuraRules.h"
#include "map/world/Auras.h"
#include "map/world/Blows.h"
#include "map/world/Book.h"
#include "map/world/Casts.h"
#include "map/world/ComboPoints.h"
#include "map/world/Death.h"
#include "map/world/Dispels.h"
#include "map/world/Duels.h"
#include "map/world/Fighting.h"
#include "map/world/Happenings.h"
#include "map/world/Immunities.h"
#include "map/world/Interrupts.h"
#include "map/world/Resisting.h"
#include "map/world/Shared.h"
#include "map/world/Shots.h"
#include "map/world/Sight.h"
#include "map/world/SpellDamage.h"
#include "map/world/Spells.h"
#include "map/world/Stats.h"
#include "map/world/Talents.h"
#include "map/world/Travel.h"
#include "map/world/WeaponBlows.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <utility>

namespace cm::map::world
{

using client::Field;
using client::Opcode;
using spells::Op;

namespace
{

double modified(gamedata::Spell const& spell, spells::Caster const& how, Op op, double value)
{
    return how.modifiers == nullptr ? value : how.modifiers->apply(spell, op, value);
}

bool is_there(std::uint8_t effects, std::size_t i) noexcept
{
    return (effects >> i & 1U) != 0;
}

std::uint8_t without(std::uint8_t effects, std::uint8_t these) noexcept
{
    return static_cast<std::uint8_t>(effects & ~these);
}

bool harms_at_once(std::uint8_t effect) noexcept
{
    return effect == spell_effect::damage || is_weapon_damage(effect);
}

// Those of its effects that put an aura.
std::uint8_t auras_among(gamedata::Spell const& spell, std::uint8_t effects) noexcept
{
    std::uint8_t out = 0;
    for (std::size_t i = 0; i < 3; ++i)
        if (is_there(effects, i) && (spell.effect.at(i) == spell_effect::aura || is_lent(spell.effect.at(i))))
            out = static_cast<std::uint8_t>(out | 1U << i);
    return out;
}

// How long its auras last on this one: what holds another player holds it less and less. Nothing: they have no end. 0: not at all.
std::optional<std::uint32_t> lasting(MapCopy const& m, entt::entity caster, entt::entity on, gamedata::Spell const& spell, spells::Caster const& how, bool hostile, bool by_a_proc)
{
    auto const lasts = spells::duration(magic(m)->spells, spell, how);
    if (!lasts || *lasts == 0 || on == caster || !harms(spell, hostile))
        return lasts;
    return held_for(m, on, spell, *lasts, by_a_proc);
}

// Those of its effects that do nothing to this one, by its immunities or because it was held so too often.
spells::Stopped kept_away(MapCopy const& m, entt::entity caster, entt::entity on, gamedata::Spell const& spell, std::uint8_t effects, bool hostile, spells::Caster const& how)
{
    auto out = stopped_by_immunity(m, caster, on, spell, effects, hostile);
    auto const auras = auras_among(spell, effects);
    if (out.whole || auras == 0 || spells::duration(magic(m)->spells, spell, how).value_or(0) == 0 || lasting(m, caster, on, spell, how, hostile, false) != 0U)
        return out;
    out.effects = static_cast<std::uint8_t>(out.effects | auras);
    out.whole = without(effects, out.effects) == 0;
    return out;
}

struct Landing
{
    gamedata::Spell const& spell;
    entt::entity caster = entt::null;
    entt::entity on = entt::null;
    SentSpell const& sent;
    SpellLanded& done;
};

void heal(MapCopy& m, Landing const& it, std::int64_t amount, bool critical)
{
    if (critical)
        amount = static_cast<std::int64_t>(static_cast<double>(amount) * m.shared().game.of(rules::Rule::combat_critical_heal));
    amount = std::max<std::int64_t>(static_cast<std::int64_t>(healing_taken(m, it.on, static_cast<double>(amount))), 0);
    auto const healed = give_health(m, it.on, amount);
    it.done.healed += static_cast<std::uint32_t>(amount);
    it.done.gained += static_cast<std::uint32_t>(std::max<std::int64_t>(healed, 0));
    it.done.critical = it.done.critical || critical;
    client::Gain const gain{.target = m.ref(it.on).guid, .caster = m.ref(it.caster).guid, .spell = it.spell.id, .amount = static_cast<std::uint32_t>(amount),
        .too_much = static_cast<std::uint32_t>(amount - healed)};
    m.send(watchers(m, it.on, true), Opcode::SMSG_SPELLHEALLOG, client::write_heal_log(gain, critical));
}

void energize(MapCopy& m, Landing const& it, std::uint8_t power, std::int64_t amount)
{
    if (power_most(m, it.on, power) == 0)
        return;
    amount = std::max<std::int64_t>(amount, 0);
    change_power(m, it.on, power, amount);
    client::Gain const gain{.target = m.ref(it.on).guid, .caster = m.ref(it.caster).guid, .spell = it.spell.id, .amount = static_cast<std::uint32_t>(amount)};
    m.send(watchers(m, it.on, true), Opcode::SMSG_SPELLENERGIZELOG, client::write_energize_log(gain, power));
}

// Its auras, all together. One that its caster holds is put only while it does.
void put(MapCopy& m, Landing const& it, std::uint8_t effects)
{
    if (it.on != it.caster && spells::is_channelled(it.spell))
        if (auto const* const cast = m.registry().try_get<Cast>(it.caster); cast == nullptr || !cast->channels || cast->spell != it.spell.id)
            return;
    auto how = caster_of(m, it.caster, it.spell);
    how.combo_points = it.sent.points;
    AuraCast cast{.spell = it.spell, .caster = m.ref(it.caster).guid, .level = it.sent.level, .effects = effects,
        .harmful = aura_harms(it.spell, effects, it.sent.harmful)};
    if (auto const lasts = lasting(m, it.caster, it.on, it.spell, how, it.sent.harmful, it.sent.by_a_proc))
        cast.lasts = std::chrono::milliseconds{*lasts};
    for (std::size_t i = 0; i < 3; ++i)
        if (is_there(effects, i))
        {
            cast.periods.at(i) = casts_nothing(it.spell, i) ? 0 : spells::period(it.spell, i, how);
            cast.amounts.at(i) = it.sent.amounts.at(i);
        }
    auto const its = put_aura(m, it.on, cast);
    if (its == 0)
        return; // a better one is there
    if (auto const left = spells::charges(it.spell, how); left != 0) // it is the last of its unit
        m.registry().get<Auras>(it.on).all.back().charges = static_cast<std::uint16_t>(std::min<std::uint32_t>(left, UINT16_MAX));
    if (cast.harmful && it.on != it.caster)
        holds(m, it.on, its, it.spell, it.sent.by_a_proc);
    purge(m, it.on, it.spell);
    settle(m, it.on);
}

void do_one(MapCopy& m, Landing const& it, std::size_t i)
{
    auto const& spell = it.spell;
    auto const on = it.on;
    auto const amount = it.sent.amounts.at(i);
    auto const power = static_cast<std::uint8_t>(std::clamp(spell.effect_misc_value.at(i), 0, 6));
    switch (spell.effect.at(i))
    {
    case spell_effect::heal: return heal(m, it, amount, it.sent.critical);
    case spell_effect::heal_as_much_as_mine: return heal(m, it, m.get(it.caster, Field::UNIT_FIELD_MAXHEALTH), false);
    case spell_effect::heal_a_part: return heal(m, it, std::int64_t{m.get(on, Field::UNIT_FIELD_MAXHEALTH)} * amount / 100, false);
    case spell_effect::energize: return energize(m, it, power, amount);
    case spell_effect::energize_a_part: return energize(m, it, power, std::int64_t{power_most(m, on, power)} * amount / 100);
    case spell_effect::raise:
    case spell_effect::raise_a_part: return offer_life(m, it.caster, on, spell, i, amount);
    case spell_effect::glyph: return put_glyph(m, on, static_cast<std::uint32_t>(spell.effect_misc_value.at(i)), it.sent.socket);
    case spell_effect::sets_of_talents: return give_sets(m, on, static_cast<std::uint8_t>(std::clamp(amount, 0, 255)));
    case spell_effect::set_of_talents: return use_set(m, on, static_cast<std::uint8_t>(std::clamp(amount - 1, 0, 255)));
    case spell_effect::duel:
        if (duel_refusal(m, it.caster, on) == spells::CastResult::none) // another may have been first
            ask_for_a_duel(m, it.caster, on);
        return;
    case spell_effect::dispel:
    case spell_effect::dispel_mechanic:
    case spell_effect::steal: return take_auras_away(m, it.caster, on, spell, i, amount);
    case spell_effect::interrupt: interrupt(m, it.caster, on, spell); return;
    case spell_effect::trigger: cast_by_a_spell(m, it.caster, static_cast<std::uint32_t>(spell.effect_trigger_spell.at(i)), on); return; // told before this one (measured)
    case spell_effect::learn: learn(m, on, static_cast<std::uint32_t>(spell.effect_trigger_spell.at(i))); return;
    default: return;
    }
}

} // namespace

float roll(MapCopy& m)
{
    auto& context = m.registry().ctx();
    auto* const dice = context.find<Dice>();
    return (dice != nullptr ? *dice : context.emplace<Dice>()).roll();
}

double aura_amount(MapCopy const& m, entt::entity caster, gamedata::Spell const& spell, std::size_t i, spells::Caster const& how, double amount)
{
    switch (spell.effect_aura.at(i))
    {
    case aura_kind::heals: return modified(spell, how, Op::periodic_damage, amount + added_by_power(m, caster, spell, i, how, PowerOf::healing));
    case aura_kind::harms:
    case aura_kind::drains: return damage_of(m, caster, spell, i, how, amount, true);
    case aura_kind::absorbs:
    case aura_kind::absorbs_for_mana: {
        constexpr std::uint8_t priest = 6; // Spell::spell_class_set: what heals makes its shields stronger, what harms those of the others
        return amount + added_by_power(m, caster, spell, i, how, spell.spell_class_set == priest ? PowerOf::healing : PowerOf::damage);
    }
    default: return amount;
    }
}

SentSpell settled(MapCopy& m, Leaving const& leaving)
{
    auto const& [spell, caster, on, effects, given, hostile, instead, left] = leaving;
    auto how = given;
    how.combo_points = combo_points(m, caster, on == caster ? entt::entity{entt::null} : on);
    SentSpell out{.spell = spell.id, .effects = effects, .level = level_of(m, caster), .points = how.combo_points, .harmful = hostile,
        .flies = on != caster && spell.speed > 0};
    if (auto const* const row = spell_of(m, spell.id); row != nullptr && spells::schools_of(*row) != spells::schools_of(spell))
        out.schools = spells::schools_of(spell);
    auto const kept = kept_away(m, caster, on, spell, effects, hostile, how);
    out.missed = missed_by(m, caster, on, spell, how, {.hostile = hostile, .immune = kept.whole});
    if (out.missed)
        return out;
    out.effects = without(effects, kept.effects);
    bool heals = false;
    bool harms = false;
    if (std::ranges::any_of(std::array{0U, 1U, 2U}, [&](std::size_t i) { return is_there(out.effects, i) && is_weapon_damage(spell.effect.at(i)); }))
    {
        out.damage = std::max(0.0, modified(spell, how, Op::damage, weapon_damage(m, caster, spell, out.effects, how)));
        harms = true;
    }
    for (std::size_t i = 0; i < 3; ++i)
    {
        if (!is_there(out.effects, i) || is_weapon_damage(spell.effect.at(i)))
            continue;
        double amount = instead && i == 0 ? *instead : spells::amount(spell, i, how).at(roll(m));
        if (spell.effect.at(i) == spell_effect::damage)
        {
            auto const dice = is_finishing(spell) ? static_cast<double>(roll(m)) : 0;
            out.damage += damage_of(m, caster, spell, i, how, amount, false, dice);
            harms = true;
            continue;
        }
        if (spell.effect.at(i) == spell_effect::combo_points)
        {
            win_combo_points(m, caster, on, static_cast<std::int32_t>(amount), spell);
            continue;
        }
        if (spell.effect.at(i) == spell_effect::heal)
        {
            amount = left * std::max(0.0, modified(spell, how, Op::damage, amount + added_by_power(m, caster, spell, i, how, PowerOf::healing)));
            heals = true;
        }
        else if (spell.effect.at(i) == spell_effect::aura || is_lent(spell.effect.at(i)))
            amount = aura_amount(m, caster, spell, i, how, amount);
        out.amounts.at(i) = static_cast<std::int32_t>(std::lround(amount));
    }
    out.damage *= left;
    if (heals || (harms && on != caster))
        out.critical = is_critical(m, caster, heals ? entt::entity{entt::null} : on, spell, how);
    return out;
}

void land_spell(MapCopy& m, entt::entity from, entt::entity on, SentSpell const& sent)
{
    auto const* spell = spell_of(m, sent.spell);
    if (spell == nullptr) // the tables were changed meanwhile
        return;
    if (sent.schools != 0)
        spell = &of_schools(m, *spell, sent.schools);
    auto const it_missed = [&](client::Miss why) { // the two fight, and it is heard of; not between friends
        if (sent.harmful)
            strike(m, {.by = from, .on = on, .hit = {.kind = strikes_with_a_weapon(*spell) ? Hit::Kind::ability : Hit::Kind::magic, .hand = hand_of(*spell),
                                                 .spell = spell->id, .schools = spells::schools_of(*spell), .missed = why, .by_a_proc = sent.by_a_proc, .from = sent.from}});
    };
    if (sent.missed)
        return it_missed(*sent.missed);
    // An immunity may have come while it was on its way.
    auto effects = sent.effects;
    if (on != from)
    {
        auto how = caster_of(m, from, *spell);
        how.combo_points = sent.points;
        auto const kept = kept_away(m, from, on, *spell, effects, sent.harmful, how);
        if (kept.whole)
        {
            tell_immune(m, from, on, spell->id, false);
            return it_missed(client::Miss::immune);
        }
        effects = without(effects, kept.effects);
    }
    SpellLanded done{.by = m.ref(from), .on = m.ref(on), .spell = spell->id, .harmful = sent.harmful, .by_a_proc = sent.by_a_proc, .from = sent.from};
    Landing const it{.spell = *spell, .caster = from, .on = on, .sent = sent, .done = done};
    auto auras = auras_among(*spell, effects);
    if (sent.flies && auras != 0)
        put(m, it, std::exchange(auras, std::uint8_t{0}));
    bool struck = false;
    for (std::size_t i = 0; i < 3; ++i)
    {
        if (!is_there(effects, i))
            continue;
        if (is_there(auras, i))
            put(m, it, std::exchange(auras, std::uint8_t{0}));
        else if (harms_at_once(spell->effect.at(i)))
        {
            if (std::exchange(struck, true))
                continue; // one blow for all of them
            harm(m, {.spell = *spell, .by = from, .on = on, .level = sent.level, .amount = sent.damage, .critical = sent.critical, .by_a_proc = sent.by_a_proc, .from = sent.from});
            if (life_of(m, on) != Life::alive || (sent.harmful && !may_strike(m, from, on)))
                return; // it died, or its duel is over: the rest is lost
        }
        else if (spell->effect.at(i) != spell_effect::aura && !is_lent(spell->effect.at(i)))
            do_one(m, it, i);
    }
    if (!struck && (sent.harmful || is_helpful(*spell))) // what one that harms gives its caster besides is no event
        happened(m, done);
}

bool is_done_here(gamedata::Spell const& spell, std::size_t effect) noexcept
{
    constexpr std::uint32_t hearthstone = 8690; // its script does nothing that shows
    switch (spell.effect.at(effect))
    {
    case 0:
    case spell_effect::damage:
    case spell_effect::weapon_damage:
    case spell_effect::weapon_damage_too:
    case spell_effect::weapon_part:
    case spell_effect::normal_weapon_damage:
    case spell_effect::combo_points:
    case spell_effect::interrupt:
    case spell_effect::aura:
    case spell_effect::ground:
    case spell_effect::party_aura:
    case spell_effect::raid_aura:
    case spell_effect::heal:
    case spell_effect::energize:
    case spell_effect::trigger:
    case spell_effect::learn:
    case spell_effect::raise:
    case spell_effect::raise_a_part:
    case spell_effect::glyph:
    case spell_effect::dispel:
    case spell_effect::dispel_mechanic:
    case spell_effect::steal:
    case spell_effect::duel:
    case spell_effect::sets_of_talents:
    case spell_effect::set_of_talents:
    case spell_effect::heal_as_much_as_mine:
    case spell_effect::heal_a_part:
    case spell_effect::energize_a_part: return true;
    case spell_effect::teleport: return spell.implicit_target_a.at(effect) == home || spell.implicit_target_b.at(effect) == home;
    case spell_effect::script: return spell.id == hearthstone;
    default: return false;
    }
}

bool has_a_home(MapCopy const& m, entt::entity who)
{
    auto const& sheet = m.registry().get<Character>(who).rows.character_sheet;
    return sheet && sheet->home_map_id && sheet->home_x && sheet->home_y && sheet->home_z;
}

void go_home(MapCopy& m, entt::entity who)
{
    auto const& sheet = *m.registry().get<Character>(who).rows.character_sheet;
    send_to(m, who, {.map = static_cast<std::uint32_t>(*sheet.home_map_id),
                        .place = {static_cast<float>(*sheet.home_x), static_cast<float>(*sheet.home_y), static_cast<float>(*sheet.home_z), m.place(who).orientation}});
}

} // namespace cm::map::world
