// SPDX-License-Identifier: MIT
#include "game/spells/Checks.h"

#include "game/spells/Attributes.h"

#include <algorithm>

namespace cm::spells
{

namespace
{

constexpr std::uint8_t class_warrior = 1;
constexpr std::uint8_t class_rogue = 4;
constexpr std::uint8_t effect_puts_aura = 6;
constexpr std::uint8_t effect_learn = 36;
constexpr std::uint8_t effect_dispel = 38;
constexpr std::uint8_t effect_dispel_mechanic = 108;
constexpr std::uint8_t effect_steal = 126;
constexpr std::uint8_t class_weapon = 2;
constexpr std::uint8_t slot_main_hand = 15;
constexpr std::uint8_t slot_off_hand = 16;
constexpr std::uint8_t slot_ranged = 17;
constexpr std::uint32_t item_target = 0x10; // of Spell::targets
constexpr std::uint8_t facing_target = 0x01; // of Spell::facing_caster_flags
constexpr std::uint32_t too_far_above = 10; // levels: a rank is not for who is that much under it

namespace aura
{
constexpr std::uint16_t possessed = 2;
constexpr std::uint16_t confused = 5;
constexpr std::uint16_t charmed = 6;
constexpr std::uint16_t fears = 7;
constexpr std::uint16_t stunned = 12;
constexpr std::uint16_t pacified = 25;
constexpr std::uint16_t silenced = 27;
constexpr std::uint16_t immune_to_aura = 38;
constexpr std::uint16_t immune_to_school = 39;
constexpr std::uint16_t immune_to_dispel_type = 41;
constexpr std::uint16_t pacified_and_silenced = 60;
constexpr std::uint16_t immune_to_mechanic = 77;
constexpr std::uint16_t mounted = 78;
constexpr std::uint16_t charmed_around = 177;
constexpr std::uint16_t immune_to_school_auras = 267;
} // namespace aura

bool has(std::uint32_t mask, std::uint32_t bit) noexcept
{
    return (mask & bit) != 0;
}
// A state by its number, 0: none asked.
bool in_state(Auras const* auras, std::uint8_t state)
{
    return auras != nullptr && state >= 1 && state <= 32 && has(auras->states(), 1U << (state - 1U));
}
bool has_spell(Auras const* auras, std::uint32_t spell)
{
    return auras != nullptr && auras->has(spell);
}

// 4 and 5, but the ammunition: what must be in the hands.
Refusal held_refusal(gamedata::Spell const& spell, Belongings const& belongings)
{
    auto const item_class = static_cast<std::uint32_t>(std::int32_t{spell.equipped_item_class});
    auto const mask = static_cast<std::uint32_t>(spell.equipped_item_subclass);
    auto const worn = [&](auto&& will_do) { return std::ranges::any_of(belongings.worn(), will_do); };
    // An item it is cast on is looked at by who has it, not here. A class without a subclass asks nothing.
    if (spell.equipped_item_class >= 0 && mask != 0 && !has(spell.targets, item_target))
    {
        auto const fits = [&](Equipped const& item) {
            return item.item_class == spell.equipped_item_class && has(mask, 1U << (item.subclass % 32U));
        };
        auto const fits_in = [&](std::uint8_t slot) { return worn([&](Equipped const& item) { return item.slot == slot && fits(item); }); };
        bool const main_hand = has(spell.attributes_ex_c, attribute_ex_c::main_hand_weapon);
        bool const off_hand = has(spell.attributes_ex_c, attribute_ex_c::off_hand_weapon);
        if (main_hand && !fits_in(slot_main_hand))
            return {CastResult::equipped_item_class_mainhand, item_class, mask};
        if (off_hand && !fits_in(slot_off_hand))
            return {CastResult::equipped_item_class_offhand, item_class, mask};
        if (!main_hand && !off_hand && !worn(fits))
            return {CastResult::equipped_item_class, item_class, mask};
    }
    if (has(spell.attributes, attribute::ranged_slot) &&
        !worn([](Equipped const& item) { return item.slot == slot_ranged && item.item_class == class_weapon; }))
        return {CastResult::equipped_item_class, item_class, mask};
    return {};
}
// 4: tools, and what is used up.
Refusal carried_refusal(gamedata::SpellData const& data, gamedata::Spell const& spell, Belongings const& belongings)
{
    for (auto const tool : spell.totem)
        if (tool != 0 && belongings.count(tool) == 0)
            return {CastResult::totems, tool};
    for (auto const category : spell.required_totem_category)
        if (auto const* const row = category != 0 ? data.totem_categories.find(category) : nullptr;
            row != nullptr && !belongings.has_tool(row->type, row->mask))
            return {CastResult::totem_category, category};
    for (std::size_t i = 0; i < spell.reagent.size(); ++i)
        if (spell.reagent[i] > 0 && spell.reagent_count[i] > 0)
        {
            auto const item = static_cast<std::uint32_t>(spell.reagent[i]);
            if (belongings.count(item) < static_cast<std::uint32_t>(spell.reagent_count[i]))
                return {CastResult::reagents, item};
        }
    return {};
}

// 6. The points are a rogue's for the clients before 3.3.5a, anyone's but a warrior's since.
CastResult no_points(link::Expansion version, CasterState const& state) noexcept
{
    if (state.class_id == 0)
        return state.warrior ? CastResult::caster_aurastate : CastResult::no_combo_points;
    bool const named = version >= link::Expansion::wotlk ? state.class_id != class_warrior : state.class_id == class_rogue;
    return named ? CastResult::no_combo_points : CastResult::caster_aurastate;
}

// 7
Refusal distance_refusal(gamedata::SpellData const& data, gamedata::Spell const& spell, Caster const& caster, Request const& request)
{
    if (auto const* const target = request.target; target != nullptr)
        return target->aimed.itself ? Refusal{}
                                    : range_refusal(data, spell, range(data, spell, caster, target->aim), target->distance, request.finishing);
    if (request.place_distance)
        return range_refusal(data, spell, range(data, spell, caster, {}), *request.place_distance, request.finishing);
    return {};
}

// 8. The official servers always write a 0 after not_ready: the client lets go of a recovery it holds until an event.
Refusal cooldown_refusal(gamedata::Spell const& spell, Cooldowns const& cooldowns, Request const& request)
{
    constexpr std::uint32_t let_go = 0;
    if (cooldowns.left(spell, request.item, request.item_recovery.category, request.now) > Time{request.early_ms})
    {
        if (request.item != 0 && !has(spell.attributes, attribute::recovery_on_event))
            return {CastResult::item_not_ready};
        return {CastResult::not_ready, let_go};
    }
    if (!request.finishing && cooldowns.global_left(spell, request.now) > Time{request.early_ms})
        return {CastResult::not_ready, let_go};
    return {};
}

// 9
Refusal cost_refusal(gamedata::SpellData const& data, gamedata::Spell const& spell, Caster const& caster, CasterState const& state)
{
    auto const price = cost(data, spell, caster, state.powers);
    if (price.runes != std::array<std::uint8_t, 3>{} && !choose_runes(state.runes, price.runes))
        return {CastResult::no_power};
    if (price.amount == 0)
        return {};
    if (price.power == power::health) // it may not die of it
        return {state.powers.health > price.amount ? CastResult::none : CastResult::no_power};
    return {state.powers.now[static_cast<std::size_t>(price.power)] >= price.amount ? CastResult::none : CastResult::no_power};
}

// 10
Refusal control_refusal(gamedata::Spell const& spell, CasterState const& state)
{
    if (has(spell.attributes_ex_c, attribute_ex_c::any_condition) ||
        has(spell.attributes_ex_e, attribute_ex_e::any_caster_state) || has(spell.attributes_ex_f, attribute_ex_f::no_attack))
        return {};
    struct Control
    {
        bool stops;
        CastResult why;
        std::array<std::uint16_t, 3> auras; // that do it
    };
    std::array const controls{
        Control{state.charmed, CastResult::charmed, {aura::charmed, aura::charmed_around, aura::possessed}},
        Control{state.stunned && !has(spell.attributes_ex_e, attribute_ex_e::while_stunned), CastResult::stunned, {aura::stunned}},
        Control{state.silenced && spell.prevention_type == prevention::silence, CastResult::silenced,
            {aura::silenced, aura::pacified_and_silenced}},
        Control{state.pacified && spell.prevention_type == prevention::pacify, CastResult::pacified,
            {aura::pacified, aura::pacified_and_silenced}},
        Control{state.fleeing && !has(spell.attributes_ex_e, attribute_ex_e::while_fleeing), CastResult::fleeing, {aura::fears}},
        Control{state.confused && !has(spell.attributes_ex_e, attribute_ex_e::while_confused), CastResult::confused, {aura::confused}},
    };
    for (auto const& control : controls)
    {
        if (!control.stops)
            continue;
        std::uint32_t mechanic = state.mechanic;
        bool rid = false;
        for (auto const& hold : state.holds)
        {
            if (hold.spell == nullptr || hold.effect >= hold.spell->effect_aura.size())
                continue;
            auto const kind = hold.spell->effect_aura[hold.effect];
            if (kind == 0 || !std::ranges::contains(control.auras, kind))
                continue;
            rid = rids_of(spell, hold);
            if (rid)
                continue;
            auto const own = hold.spell->effect_mechanic[hold.effect];
            mechanic = own != 0 ? own : hold.spell->mechanic;
            break;
        }
        if (rid)
            continue;
        return mechanic != 0 ? Refusal{CastResult::prevented_by_mechanic, mechanic} : Refusal{control.why};
    }
    return {};
}

// 11 to 15: how and where its caster stands, that a spell cast by another does not look at.
Refusal posture_refusal(gamedata::SpellData const& data, gamedata::Spell const& spell, CasterState const& state, Request const& request)
{
    if (state.mounted && !has(spell.attributes, attribute::while_mounted))
        return {state.on_taxi ? CastResult::not_on_taxi : CastResult::not_mounted};
    if (!state.standing && !has(spell.attributes, attribute::while_sitting))
        return {CastResult::not_standing};
    if (state.day && !*state.day && has(spell.attributes, attribute::by_day))
        return {CastResult::only_daytime};
    if (state.day && *state.day && has(spell.attributes, attribute::by_night))
        return {CastResult::only_nighttime};
    // What would end its aura or its channel at once keeps it from being cast.
    auto const ends = spell.aura_interrupt_flags | (is_channelled(spell) ? spell.channel_interrupt_flags : 0U);
    if (state.swimming && !*state.swimming && has(ends, aura_interrupt::not_swimming))
        return {CastResult::only_underwater};
    if (state.swimming && *state.swimming && has(ends, aura_interrupt::swimming))
        return {CastResult::only_abovewater};
    if (state.moving && stopped_by_moving(spell, request.cast_ms))
        return {CastResult::moving};
    if (!request.finishing && !state.any_form)
    {
        if (auto const form = form_refusal(data, spell, state.form); form != CastResult::none)
            return {form};
        if (has(spell.attributes, attribute::stealthed) && !state.stealthed)
            return {CastResult::only_stealthed};
    }
    return {};
}

// 16 and 17
Refusal own_state_refusal(gamedata::Spell const& spell, CasterState const& state, Request const& request)
{
    if (state.any_state)
        return {};
    if ((!request.triggered || request.by_aura) && state.in_combat && has(spell.attributes, attribute::out_of_combat))
        return {CastResult::affecting_combat};
    if ((spell.caster_aura_state != 0 && !in_state(state.auras, spell.caster_aura_state)) ||
        in_state(state.auras, spell.exclude_caster_aura_state) ||
        (spell.caster_aura_spell != 0 && !has_spell(state.auras, spell.caster_aura_spell)) ||
        (spell.exclude_caster_aura_spell != 0 && has_spell(state.auras, spell.exclude_caster_aura_spell)))
        return {CastResult::caster_aurastate};
    return {};
}

// 18
Refusal place_refusal(gamedata::Spell const& spell, CasterState const& state)
{
    if (state.reputation && spell.min_faction != 0 && *state.reputation < spell.min_reputation)
        return {CastResult::reputation};
    if (state.area_needed != 0)
        return {CastResult::requires_area, state.area_needed};
    if (state.wrong_area)
        return {CastResult::incorrect_area};
    if (state.outdoors && *state.outdoors && has(spell.attributes, attribute::indoors))
        return {CastResult::only_indoors};
    if (state.outdoors && !*state.outdoors && has(spell.attributes, attribute::outdoors))
        return {has_aura(spell, aura::mounted) ? CastResult::no_mounts_allowed : CastResult::only_outdoors};
    if (state.can_fly && !*state.can_fly && has(spell.attributes_ex_d, attribute_ex_d::flying_area))
        return {CastResult::not_here};
    if (state.battleground && !*state.battleground && has(spell.attributes_ex_c, attribute_ex_c::battleground))
        return {CastResult::only_battlegrounds};
    if (state.raid && *state.raid && has(spell.attributes_ex_f, attribute_ex_f::not_in_raid))
        return {CastResult::not_in_raid_instance};
    return {};
}

// Of 19. A spell that does something else is cast all the same, unless a bit says that this effect is what it is for.
CastResult dispel_refusal(gamedata::Spell const& spell, std::uint8_t found) noexcept
{
    bool dispels = false; // or steals
    bool only_steals = true;
    bool other = false;
    bool matters = false;
    for (std::size_t i = 0; i < spell.effect.size(); ++i)
    {
        auto const effect = spell.effect[i];
        if (effect != effect_dispel && effect != effect_dispel_mechanic && effect != effect_steal)
        {
            other = other || effect != 0;
            continue;
        }
        if (has(found, 1U << i))
            return CastResult::none;
        dispels = true;
        only_steals = only_steals && effect == effect_steal;
        matters = matters || has(spell.attributes_ex_d, attribute_ex_d::fails_with_nothing_to_dispel << i);
    }
    if (!dispels || (other && !matters))
        return CastResult::none;
    return only_steals ? CastResult::nothing_to_steal : CastResult::nothing_to_dispel;
}

// 19: there is one, in the state it asks.
Refusal target_state_refusal(gamedata::Spell const& spell, CasterState const& state, TargetState const& target)
{
    bool const another = !target.aimed.itself;
    if (!another && target_needed(spell).where == Where::target && has(spell.attributes_ex, attribute_ex::not_on_caster))
        return {CastResult::bad_targets};
    if (!state.any_state && (in_state(target.auras, spell.exclude_target_aura_state) ||
                                (another && spell.target_aura_state != 0 && !in_state(target.auras, spell.target_aura_state))))
        return {CastResult::target_aurastate};
    if ((spell.target_aura_spell != 0 && !has_spell(target.auras, spell.target_aura_spell)) ||
        (spell.exclude_target_aura_spell != 0 && has_spell(target.auras, spell.exclude_target_aura_spell)))
        return {CastResult::target_aurastate};
    if (another && target.in_combat && has(spell.attributes_ex, attribute_ex::peaceful_target))
        return {CastResult::target_affecting_combat};
    return {target.to_dispel ? dispel_refusal(spell, *target.to_dispel) : CastResult::none};
}

// 20: it is one of those the spell is for.
Refusal target_kind_refusal(gamedata::Spell const& spell, Request const& request, TargetState const& target)
{
    bool const another = !target.aimed.itself;
    bool const any_state = has(spell.attributes_ex_c, attribute_ex_c::any_condition) ||
                           has(spell.attributes_ex_e, attribute_ex_e::any_target_state);
    if (another && ((target.on_taxi && !any_state && !has(spell.attributes, attribute::while_mounted)) || !target.seen))
        return {CastResult::bad_targets};
    // Its death comes after, and has its own sentence.
    auto aimed = target.aimed;
    aimed.alive = true;
    if (auto const side = side_refusal(spell, &aimed); side != CastResult::none)
        return {side};
    if (another)
    {
        if ((has(spell.attributes_ex_c, attribute_ex_c::on_player) && !target.player) ||
            (has(spell.attributes_ex_e, attribute_ex_e::not_on_player) && target.player))
            return {CastResult::bad_targets};
        auto const kind = target.creature_type >= 1 && target.creature_type <= 32 ? 1U << (target.creature_type - 1U) : 0U;
        if (spell.target_creature_type != 0 && !has(spell.target_creature_type, kind))
            return {target.player ? CastResult::target_is_player : CastResult::bad_targets};
    }
    if (spell.max_target_level != 0 && target.level > spell.max_target_level)
        return {CastResult::highlevel};
    if (another && !request.triggered && too_high_for(spell, target.level))
        return {CastResult::lowlevel};
    return {};
}

// 21 to 25
Refusal reach_refusal(gamedata::SpellData const& data, gamedata::Spell const& spell, Request const& request, TargetState const& target)
{
    if (auto const why = side_refusal(spell, &target.aimed); why != CastResult::none) // only its death is left
        return {why};
    if (!target.aimed.itself)
    {
        bool const looks = request.triggered ? has(spell.attributes_ex_e, attribute_ex_e::always_in_sight)
                                             : !has(spell.attributes_ex_b, attribute_ex_b::through_walls);
        if (looks && !target.in_sight)
            return {CastResult::line_of_sight};
        if (!request.triggered && (!request.finishing || request.cast_ms != 0))
        {
            if (!target.in_front && has(spell.facing_caster_flags | std::uint32_t{request.facing_caster_flags}, facing_target))
                return {CastResult::unit_not_infront};
            if (!target.behind && is_from_behind(spell, data.version))
                return {CastResult::not_behind};
        }
    }
    return {target.better_aura && !has(spell.attributes_ex_d, attribute_ex_d::never_bounces) ? CastResult::aura_bounced : CastResult::none};
}

// 19 to 25
Refusal target_refusal(gamedata::SpellData const& data, gamedata::Spell const& spell, CasterState const& state, Request const& request)
{
    if (target_needed(spell).where == Where::pet)
        return {state.pet_alive || has(spell.attributes_ex_b, attribute_ex_b::dead_target) ? CastResult::none : CastResult::targets_dead};
    auto const* const target = request.target;
    if (target == nullptr)
    {
        if (auto const why = side_refusal(spell, nullptr); why != CastResult::none)
            return {why};
        bool const looks = !request.triggered && !has(spell.attributes_ex_b, attribute_ex_b::through_walls);
        return {request.place_distance && looks && !request.place_in_sight ? CastResult::line_of_sight : CastResult::none};
    }
    if (auto const refused = target_state_refusal(spell, state, *target))
        return refused;
    if (auto const refused = target_kind_refusal(spell, request, *target))
        return refused;
    return reach_refusal(data, spell, request, *target);
}

} // namespace

CastResult form_refusal(gamedata::SpellData const& data, gamedata::Spell const& spell, std::uint8_t form) noexcept
{
    // A talent that teaches a spell names the stances of that spell: they are not its own.
    if (has_effect(spell, effect_learn))
        return CastResult::none;
    auto const in = [form](std::array<std::uint32_t, 2> const& forms) {
        return form >= 1 && form <= 64 && has(forms[(form - 1U) / 32U], 1U << ((form - 1U) % 32U));
    };
    bool const needs_one = spell.shapeshift_mask[0] != 0 || spell.shapeshift_mask[1] != 0;
    if (in(spell.shapeshift_exclude))
        return CastResult::not_shapeshift;
    if (in(spell.shapeshift_mask))
        return CastResult::none;
    auto const* const row = form != 0 ? data.forms.find(form) : nullptr;
    if (row != nullptr && !has(row->flags, gamedata::ShapeshiftForm::is_stance)) // it is no longer itself
    {
        if (has(spell.attributes, attribute::not_shapeshifted))
            return CastResult::not_shapeshift;
        return needs_one ? CastResult::only_shapeshift : CastResult::none;
    }
    return needs_one && !has(spell.attributes_ex_b, attribute_ex_b::without_its_form) ? CastResult::only_shapeshift : CastResult::none;
}

Refusal item_refusal(gamedata::SpellData const& data, gamedata::Spell const& spell, Belongings const& belongings)
{
    if (auto const refused = carried_refusal(data, spell, belongings))
        return refused;
    return held_refusal(spell, belongings);
}

Refusal range_refusal(gamedata::SpellData const& data, gamedata::Spell const& spell, Range const& range, float distance, bool finishing)
{
    if (distance > range.most + (finishing ? range_leeway(data, spell, range) : 0))
        return {CastResult::out_of_range};
    if (range.least > 0 && distance < range.least)
        return {CastResult::too_close};
    return {};
}

bool rids_of(gamedata::Spell const& spell, Hold const& hold) noexcept
{
    auto const* const held = hold.spell;
    if (held == nullptr || hold.effect >= held->effect_aura.size() || !has(spell.attributes_ex, attribute_ex::immunity_purges) ||
        has(held->attributes, attribute::no_immunities))
        return false;
    for (std::size_t i = 0; i < spell.effect.size(); ++i)
    {
        if (spell.effect[i] != effect_puts_aura)
            continue;
        auto const what = static_cast<std::uint32_t>(spell.effect_misc_value[i]);
        switch (spell.effect_aura[i])
        {
        case aura::immune_to_aura:
            if (what == held->effect_aura[hold.effect])
                return true;
            break;
        case aura::immune_to_school:
        case aura::immune_to_school_auras:
            if (!has(held->attributes_ex_b, attribute_ex_b::no_school_immunities) && has(what, schools_of(*held)))
                return true;
            break;
        case aura::immune_to_dispel_type:
            if (what == held->dispel_type)
                return true;
            break;
        case aura::immune_to_mechanic:
            if (what != 0 && (what == held->mechanic || what == held->effect_mechanic[hold.effect]))
                return true;
            break;
        default: break;
        }
    }
    return false;
}

bool too_high_for(gamedata::Spell const& spell, std::uint32_t level) noexcept
{
    // On a unit; then on a group, a raid, one's pet, friends, enemies, an owner, around who casts.
    auto const puts_aura = [](std::uint8_t effect) {
        return effect == effect_puts_aura || effect == 35 || effect == 65 || effect == 119 || effect == 128 || effect == 129 || effect == 143;
    };
    // On an enemy; on those around, or in front.
    auto const harms = [](std::uint8_t target) { return target == 6 || target == 15 || target == 16 || target == 24; };
    return spell.spell_level > level + too_far_above && !has(spell.attributes_ex_b, attribute_ex_b::any_level_target) &&
           !has(spell.attributes, attribute::is_debuff) && std::ranges::any_of(spell.effect, puts_aura) &&
           std::ranges::none_of(spell.implicit_target_a, harms);
}

bool cuts_channel(gamedata::Spell const& spell, gamedata::Spell const& channel) noexcept
{
    if (is_channelled(spell)) // there is one channel
        return true;
    if (is_next_swing(spell) || (is_auto_repeat(spell) && !has(spell.attributes_ex_c, attribute_ex_c::stops_auto_repeat)))
        return false;
    return !has(spell.attributes_ex_d | channel.attributes_ex_d, attribute_ex_d::while_casting) &&
           !has(channel.attributes_ex_e, attribute_ex_e::acts_during_channel);
}

bool stopped_by_moving(gamedata::Spell const& spell, std::uint32_t cast_ms) noexcept
{
    constexpr auto steps = aura_interrupt::moving | aura_interrupt::turning;
    if (is_auto_repeat(spell))
        return false; // it waits by itself for who shoots to stop
    if (has(spell.aura_interrupt_flags, aura_interrupt::standing))
        return true;
    if (is_channelled(spell) && has(spell.channel_interrupt_flags, steps))
        return true;
    // At once, but its aura would not outlive a step: Feign Death.
    return (spell.interrupt_flags & interrupt::moving) != 0 && (cast_ms > 0 || has(spell.aura_interrupt_flags, steps));
}

Refusal check(gamedata::SpellData const& data, gamedata::Spell const& spell, Caster const& caster, CasterState const& state,
              Cooldowns const& cooldowns, Request const& request)
{
    bool const asked = !request.triggered;
    if (asked && !request.finishing && (!state.known || is_passive(spell)))
        return {CastResult::not_known};
    if (!state.alive && !has(spell.attributes, attribute::while_dead))
        return {CastResult::caster_dead};
    if (asked && state.casting && !request.finishing && !is_next_swing(spell) && !is_auto_repeat(spell) &&
        !has(spell.attributes_ex_d, attribute_ex_d::while_casting))
        return {CastResult::spell_in_progress};
    if (state.belongings != nullptr)
    {
        if (auto const refused = asked ? item_refusal(data, spell, *state.belongings) : held_refusal(spell, *state.belongings))
            return refused;
        if (!state.ammunition && has(spell.attributes, attribute::ranged_slot))
            return {CastResult::no_ammo};
    }
    if (asked)
    {
        if (has(spell.attributes_ex, attribute_ex::finishing) && !state.combo_points && !state.any_state)
            return {no_points(data.version, state)};
        // The end of what took no time: nobody moved.
        if (!request.finishing || request.cast_ms != 0)
            if (auto const refused = distance_refusal(data, spell, caster, request))
                return refused;
        if (auto const refused = cooldown_refusal(spell, cooldowns, request))
            return refused;
        if (request.item == 0)
            if (auto const refused = cost_refusal(data, spell, caster, state))
                return refused;
    }
    if (target_needed(spell).where == Where::pet && !state.has_pet)
        return {CastResult::no_pet};
    if (asked)
    {
        if (auto const refused = control_refusal(spell, state))
            return refused;
        if (auto const refused = posture_refusal(data, spell, state, request))
            return refused;
    }
    if (auto const refused = own_state_refusal(spell, state, request))
        return refused;
    if (auto const refused = place_refusal(spell, state))
        return refused;
    if (auto const refused = target_refusal(data, spell, state, request))
        return refused;
    if (spell.requires_spell_focus != 0 && !state.near_focus)
        return {CastResult::requires_spell_focus, spell.requires_spell_focus};
    return {};
}

} // namespace cm::spells
