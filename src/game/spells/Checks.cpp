// SPDX-License-Identifier: MIT
#include "game/spells/Checks.h"

#include "game/spells/Attributes.h"

#include <algorithm>

namespace cm::spells
{

namespace
{

constexpr std::uint16_t aura_mounted = 78;
constexpr std::uint8_t effect_learn = 36;
constexpr std::uint8_t class_weapon = 2;
constexpr std::uint8_t slot_main_hand = 15;
constexpr std::uint8_t slot_off_hand = 16;
constexpr std::uint8_t slot_ranged = 17;
constexpr std::uint32_t item_target = 0x10; // of Spell::targets
constexpr std::uint8_t facing_target = 0x01; // of Spell::facing_caster_flags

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

Refusal cooldown_refusal(gamedata::Spell const& spell, Cooldowns const& cooldowns, Request const& request)
{
    if (is_passive(spell) || request.triggered)
        return {};
    if (auto const left = cooldowns.left(spell, request.item, request.item_recovery.category, request.now); left > 0)
    {
        // Only not_ready lets the client forget a recovery it holds until an event.
        if (request.item != 0 && !has(spell.attributes, attribute::recovery_on_event))
            return {CastResult::item_not_ready};
        return {CastResult::not_ready};
    }
    if (!request.finishing && cooldowns.global_left(spell, request.now) > 0)
        return {CastResult::not_ready};
    return {};
}

Refusal caster_refusal(gamedata::SpellData const& data, gamedata::Spell const& spell, CasterState const& state,
                       Request const& request)
{
    if (!state.alive && !has(spell.attributes, attribute::while_dead))
        return {CastResult::caster_dead};
    if (request.triggered)
        return {};
    if (!state.standing && !has(spell.attributes, attribute::while_sitting))
        return {CastResult::not_standing};
    if (state.in_combat && has(spell.attributes, attribute::out_of_combat))
        return {CastResult::affecting_combat};
    if (state.outdoors && !*state.outdoors && has(spell.attributes, attribute::outdoors))
        return {has_aura(spell, aura_mounted) ? CastResult::no_mounts_allowed : CastResult::only_outdoors};
    if (state.outdoors && *state.outdoors && has(spell.attributes, attribute::indoors))
        return {CastResult::only_indoors};
    if (state.day && !*state.day && has(spell.attributes, attribute::by_day))
        return {CastResult::only_daytime};
    if (state.day && *state.day && has(spell.attributes, attribute::by_night))
        return {CastResult::only_nighttime};
    if (!request.finishing)
    {
        if (auto const form = form_refusal(data, spell, state.form); form != CastResult::none)
            return {form};
        if (has(spell.attributes, attribute::stealthed) && !state.stealthed)
            return {CastResult::only_stealthed};
    }
    if ((spell.caster_aura_state != 0 && !in_state(state.auras, spell.caster_aura_state)) ||
        in_state(state.auras, spell.exclude_caster_aura_state) ||
        (spell.caster_aura_spell != 0 && !has_spell(state.auras, spell.caster_aura_spell)) ||
        (spell.exclude_caster_aura_spell != 0 && has_spell(state.auras, spell.exclude_caster_aura_spell)))
        return {CastResult::caster_aurastate};
    if (has(spell.attributes_ex, attribute_ex::finishing) && !state.combo_points)
        return {state.warrior ? CastResult::caster_aurastate : CastResult::no_combo_points};
    if (state.moving && stopped_by_moving(spell, request.cast_ms))
        return {CastResult::moving};
    return {};
}

Refusal target_refusal(gamedata::Spell const& spell, CasterState const& state, Request const& request)
{
    if (target_needed(spell).where == Where::pet)
    {
        if (!state.has_pet)
            return {CastResult::no_pet};
        return {state.pet_alive || has(spell.attributes_ex_b, attribute_ex_b::dead_target) ? CastResult::none
                                                                                           : CastResult::targets_dead};
    }
    auto const* const target = request.target;
    if (target == nullptr)
        return {side_refusal(spell, nullptr)};
    if (in_state(target->auras, spell.exclude_target_aura_state))
        return {CastResult::target_aurastate};
    if ((spell.target_aura_spell != 0 && !has_spell(target->auras, spell.target_aura_spell)) ||
        (spell.exclude_target_aura_spell != 0 && has_spell(target->auras, spell.exclude_target_aura_spell)))
        return {CastResult::target_aurastate};
    bool const another = !target->aimed.itself;
    bool const any_state = has(spell.attributes_ex_c, attribute_ex_c::any_condition) ||
                           has(spell.attributes_ex_e, attribute_ex_e::any_target_state);
    if (another)
    {
        if (spell.target_aura_state != 0 && !in_state(target->auras, spell.target_aura_state))
            return {CastResult::target_aurastate};
        if (target->on_taxi && !any_state && !has(spell.attributes, attribute::while_mounted))
            return {CastResult::bad_targets};
        if (!target->seen)
            return {CastResult::bad_targets};
        if (!request.triggered && !target->in_sight && !has(spell.attributes_ex_b, attribute_ex_b::through_walls))
            return {CastResult::line_of_sight};
        if ((has(spell.attributes_ex_c, attribute_ex_c::on_player) && !target->player) ||
            (has(spell.attributes_ex_e, attribute_ex_e::not_on_player) && target->player))
            return {CastResult::bad_targets};
    }
    if (auto const side = side_refusal(spell, &target->aimed); side != CastResult::none)
        return {side};
    if (another)
    {
        auto const kind = target->creature_type >= 1 && target->creature_type <= 32 ? 1U << (target->creature_type - 1U) : 0U;
        if (spell.target_creature_type != 0 && !has(spell.target_creature_type, kind))
            return {target->player ? CastResult::target_is_player : CastResult::bad_targets};
        if (target->in_combat && has(spell.attributes_ex, attribute_ex::peaceful_target))
            return {CastResult::target_affecting_combat};
    }
    if (spell.max_target_level != 0 && target->level > spell.max_target_level)
        return {CastResult::highlevel};
    return {};
}

Refusal range_and_front(gamedata::SpellData const& data, gamedata::Spell const& spell, Caster const& caster, Request const& request)
{
    if (request.finishing && request.cast_ms == 0)
        return {};
    auto const* const target = request.target;
    if (target != nullptr && !target->aimed.itself)
    {
        auto const refused = range_refusal(data, spell, range(data, spell, caster, target->aim), target->distance, request.finishing);
        if (refused)
            return refused;
        if (!target->in_front && has(spell.facing_caster_flags, facing_target))
            return {CastResult::unit_not_infront};
    }
    else if (request.place_distance)
        return range_refusal(data, spell, range(data, spell, caster, {}), *request.place_distance, request.finishing);
    return {};
}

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

Refusal control_refusal(gamedata::Spell const& spell, CasterState const& state)
{
    if (has(spell.attributes_ex_c, attribute_ex_c::any_condition) ||
        has(spell.attributes_ex_e, attribute_ex_e::any_caster_state) || has(spell.attributes_ex_f, attribute_ex_f::no_attack))
        return {};
    auto const why = [&] {
        if (state.stunned && !has(spell.attributes_ex_e, attribute_ex_e::while_stunned))
            return CastResult::stunned;
        if (state.silenced && spell.prevention_type == prevention::silence)
            return CastResult::silenced;
        if (state.pacified && spell.prevention_type == prevention::pacify)
            return CastResult::pacified;
        if (state.fleeing && !has(spell.attributes_ex_e, attribute_ex_e::while_fleeing))
            return CastResult::fleeing;
        if (state.confused && !has(spell.attributes_ex_e, attribute_ex_e::while_confused))
            return CastResult::confused;
        return state.charmed ? CastResult::charmed : CastResult::none;
    }();
    if (why != CastResult::none && state.mechanic != 0)
        return {CastResult::prevented_by_mechanic, state.mechanic};
    return {why};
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
    // An item it is cast on is looked at by who has it, not here.
    if (spell.equipped_item_class >= 0 && !has(spell.targets, item_target))
    {
        auto const mask = static_cast<std::uint32_t>(spell.equipped_item_subclass);
        auto const fits = [&](Equipped const& item) {
            return item.item_class == spell.equipped_item_class && (mask == 0 || has(mask, 1U << (item.subclass % 32U)));
        };
        auto const weapon_in = [&](std::uint8_t slot) {
            return std::ranges::any_of(belongings.worn(), [&](Equipped const& item) { return item.slot == slot && item.item_class == class_weapon; });
        };
        auto const item_class = static_cast<std::uint32_t>(spell.equipped_item_class);
        if (has(spell.attributes_ex_c, attribute_ex_c::main_hand_weapon) && !weapon_in(slot_main_hand))
            return {CastResult::equipped_item_class_mainhand, item_class, mask};
        if (has(spell.attributes_ex_c, attribute_ex_c::off_hand_weapon) && !weapon_in(slot_off_hand))
            return {CastResult::equipped_item_class_offhand, item_class, mask};
        bool const armed = spell.equipped_item_class == class_weapon;
        if (std::ranges::none_of(belongings.worn(), [&](Equipped const& item) {
                return fits(item) && (!armed || (item.slot >= slot_main_hand && item.slot <= slot_ranged));
            }))
            return {CastResult::equipped_item_class, item_class, mask};
    }
    for (std::size_t i = 0; i < spell.reagent.size(); ++i)
        if (spell.reagent[i] > 0 && spell.reagent_count[i] > 0)
        {
            auto const item = static_cast<std::uint32_t>(spell.reagent[i]);
            if (belongings.count(item) < static_cast<std::uint32_t>(spell.reagent_count[i]))
                return {CastResult::reagents, item};
        }
    for (auto const tool : spell.totem)
        if (tool != 0 && belongings.count(tool) == 0)
            return {CastResult::totems, tool};
    for (auto const category : spell.required_totem_category)
        if (auto const* const row = category != 0 ? data.totem_categories.find(category) : nullptr;
            row != nullptr && !belongings.has_tool(row->type, row->mask))
            return {CastResult::totem_category, category};
    return {};
}

Refusal range_refusal(gamedata::SpellData const& data, gamedata::Spell const& spell, Range const& range, float distance, bool finishing)
{
    if (distance > range.most + (finishing ? range_leeway(data, spell, range) : 0))
        return {CastResult::out_of_range};
    if (range.least > 0 && distance < range.least)
        return {CastResult::too_close};
    return {};
}

bool stopped_by_moving(gamedata::Spell const& spell, std::uint32_t cast_ms) noexcept
{
    if (is_auto_repeat(spell))
        return false; // it waits by itself for who shoots to stop
    if (has(spell.aura_interrupt_flags, aura_interrupt::standing))
        return true;
    if (is_channelled(spell) && has(spell.channel_interrupt_flags, aura_interrupt::moving))
        return true;
    return cast_ms > 0 && (spell.interrupt_flags & interrupt::moving) != 0;
}

Refusal check(gamedata::SpellData const& data, gamedata::Spell const& spell, Caster const& caster, CasterState const& state,
              Cooldowns const& cooldowns, Request const& request)
{
    if (!request.triggered && (!state.known || is_passive(spell)))
        return {CastResult::not_known};
    if (state.casting && !request.triggered && !request.finishing && !is_next_swing(spell))
        return {CastResult::spell_in_progress};
    if (auto const refused = cooldown_refusal(spell, cooldowns, request))
        return refused;
    if (auto const refused = caster_refusal(data, spell, state, request))
        return refused;
    if (auto const refused = target_refusal(spell, state, request))
        return refused;
    if (state.area_needed != 0)
        return {CastResult::requires_area, state.area_needed};
    if (state.mounted && !request.triggered && !has(spell.attributes, attribute::while_mounted))
        return {state.on_taxi ? CastResult::not_on_taxi : CastResult::not_mounted};
    if (state.belongings != nullptr && !request.triggered)
        if (auto const refused = item_refusal(data, spell, *state.belongings))
            return refused;
    if (spell.requires_spell_focus != 0 && !state.near_focus)
        return {CastResult::requires_spell_focus, spell.requires_spell_focus};
    if (request.triggered)
        return {};
    if (auto const refused = range_and_front(data, spell, caster, request))
        return refused;
    if (request.item == 0)
        if (auto const refused = cost_refusal(data, spell, caster, state))
            return refused;
    return control_refusal(spell, state);
}

} // namespace cm::spells
