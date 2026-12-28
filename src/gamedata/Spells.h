// SPDX-License-Identifier: MIT
// The spells, as the client has them. What the server changes will be put over them when they are read.
#pragma once

#include "gamedata/Description.h"

#include <array>
#include <cstdint>
#include <string_view>

namespace cm::gamedata
{

// Its description and that of its aura are left in the database: the server does nothing with them.
struct Spell
{
    std::string_view name{};
    std::string_view rank{};
    std::uint32_t id = 0;
    std::uint32_t attributes = 0;
    std::uint32_t attributes_ex = 0;
    std::uint32_t attributes_ex_b = 0;
    std::uint32_t attributes_ex_c = 0;
    std::uint32_t attributes_ex_d = 0;
    std::uint32_t attributes_ex_e = 0;
    std::uint32_t attributes_ex_f = 0;
    std::uint32_t attributes_ex_g = 0;
    std::array<std::uint32_t, 2> shapeshift_mask{};
    std::array<std::uint32_t, 2> shapeshift_exclude{};
    std::uint32_t targets = 0;
    std::uint32_t caster_aura_spell = 0;
    std::uint32_t target_aura_spell = 0;
    std::uint32_t exclude_caster_aura_spell = 0;
    std::uint32_t exclude_target_aura_spell = 0;
    std::uint32_t recovery_time = 0;
    std::uint32_t category_recovery_time = 0;
    std::uint32_t aura_interrupt_flags = 0;
    std::uint32_t channel_interrupt_flags = 0;
    std::uint32_t proc_type_mask = 0;
    std::uint32_t proc_charges = 0;
    std::uint32_t mana_cost = 0;
    std::uint32_t mana_per_second = 0;
    std::uint32_t mana_per_second_per_level = 0;
    float speed = 0;
    std::uint32_t modal_next_spell = 0;
    std::uint32_t cumulative_aura = 0;
    std::array<std::uint32_t, 2> totem{};
    std::array<std::int32_t, 8> reagent{};
    std::array<std::int32_t, 8> reagent_count{};
    std::int32_t equipped_item_subclass = 0;
    std::uint32_t equipped_item_inv_types = 0;
    std::array<std::int32_t, 3> effect_die_sides{};
    std::array<float, 3> effect_real_points_per_level{};
    std::array<std::int32_t, 3> effect_base_points{};
    std::array<std::uint32_t, 3> effect_aura_period{}; // ms between two ticks
    std::array<float, 3> effect_amplitude{}; // a factor
    std::array<std::uint32_t, 3> effect_item_type{}; // also a mask of spells for the auras 107 and 108, before 3.3.5a
    std::array<std::int32_t, 3> effect_misc_value{};
    std::array<std::int32_t, 3> effect_misc_value_b{};
    std::array<std::int32_t, 3> effect_trigger_spell{};
    std::array<float, 3> effect_points_per_combo{};
    std::array<std::uint32_t, 3> effect_spell_class_mask_a{};
    std::array<std::uint32_t, 3> effect_spell_class_mask_b{};
    std::array<std::uint32_t, 3> effect_spell_class_mask_c{};
    std::array<float, 3> effect_chain_amplitude{}; // what is left of the damage at each jump
    std::array<float, 3> effect_bonus_coefficient{};
    std::array<std::uint32_t, 2> spell_visual{};
    std::uint32_t spell_icon = 0;
    std::uint32_t start_recovery_time = 0;
    std::array<std::uint32_t, 3> spell_class_mask{};
    std::int32_t required_areas = 0; // an area in 2.4.3, an AreaGroup in 3.3.5a

    std::uint16_t category = 0;
    std::uint16_t target_creature_type = 0;
    std::uint16_t requires_spell_focus = 0;
    std::uint16_t casting_time_index = 0;
    std::uint16_t proc_chance = 0;
    std::uint16_t max_level = 0;
    std::uint16_t base_level = 0;
    std::uint16_t spell_level = 0;
    std::uint16_t duration_index = 0;
    std::uint16_t mana_cost_per_level = 0;
    std::uint16_t mana_cost_pct = 0; // added to mana_cost
    std::uint16_t range_index = 0;
    std::array<std::uint16_t, 3> effect_dice_per_level{};
    std::array<std::uint16_t, 3> effect_radius_index{};
    std::array<std::uint16_t, 3> effect_aura{};
    std::array<std::uint16_t, 3> effect_chain_targets{};
    std::uint16_t spell_priority = 0;
    std::uint16_t start_recovery_category = 0;
    std::uint16_t max_target_level = 0;
    std::uint16_t max_targets = 0;
    std::uint16_t min_faction = 0;
    std::uint16_t min_reputation = 0;
    std::array<std::uint16_t, 2> required_totem_category{};
    std::uint16_t rune_cost = 0;
    std::uint16_t difficulty = 0;

    std::uint8_t school = 0; // 1.12.1 only: one number, where the others have SchoolMask
    std::uint8_t school_mask = 0;
    std::uint8_t cast_ui = 0;
    std::uint8_t dispel_type = 0;
    std::uint8_t mechanic = 0;
    std::uint8_t facing_caster_flags = 0;
    std::uint8_t caster_aura_state = 0;
    std::uint8_t target_aura_state = 0;
    std::uint8_t exclude_caster_aura_state = 0;
    std::uint8_t exclude_target_aura_state = 0;
    std::uint8_t interrupt_flags = 0;
    std::int8_t power_type = 0; // -2: health
    std::int8_t equipped_item_class = 0;
    std::array<std::uint8_t, 3> effect{};
    std::array<std::uint8_t, 3> effect_base_dice{1, 1, 1}; // 3.3.5a has it no more: always 1
    std::array<std::uint8_t, 3> effect_mechanic{};
    std::array<std::uint8_t, 3> implicit_target_a{};
    std::array<std::uint8_t, 3> implicit_target_b{};
    std::uint8_t spell_class_set = 0;
    std::uint8_t defense_type = 0;
    std::uint8_t prevention_type = 0;
    std::uint8_t required_aura_vision = 0;

    static constexpr auto table()
    {
        return describe(
            "dbc_spell", column<&Spell::name>("Name_lang"), column<&Spell::rank>("NameSubtext_lang"),
            column<&Spell::school>("School").nullable(), column<&Spell::school_mask>("SchoolMask").nullable(),
            column<&Spell::category>("Category"), column<&Spell::cast_ui>("CastUI").nullable(),
            column<&Spell::dispel_type>("DispelType"), column<&Spell::mechanic>("Mechanic"),
            column<&Spell::attributes>("Attributes"), column<&Spell::attributes_ex>("AttributesEx"),
            column<&Spell::attributes_ex_b>("AttributesExB"), column<&Spell::attributes_ex_c>("AttributesExC"),
            column<&Spell::attributes_ex_d>("AttributesExD"), column<&Spell::attributes_ex_e>("AttributesExE").nullable(),
            column<&Spell::attributes_ex_f>("AttributesExF").nullable(),
            column<&Spell::attributes_ex_g>("AttributesExG").nullable(),
            column<&Spell::shapeshift_mask>("ShapeshiftMask").nullable(),
            column<&Spell::shapeshift_exclude>("ShapeshiftExclude").nullable(), column<&Spell::targets>("Targets"),
            column<&Spell::target_creature_type>("TargetCreatureType"), column<&Spell::requires_spell_focus>("RequiresSpellFocus"),
            column<&Spell::facing_caster_flags>("FacingCasterFlags").nullable(),
            column<&Spell::caster_aura_state>("CasterAuraState"), column<&Spell::target_aura_state>("TargetAuraState"),
            column<&Spell::exclude_caster_aura_state>("ExcludeCasterAuraState").nullable(),
            column<&Spell::exclude_target_aura_state>("ExcludeTargetAuraState").nullable(),
            column<&Spell::caster_aura_spell>("CasterAuraSpell").nullable(),
            column<&Spell::target_aura_spell>("TargetAuraSpell").nullable(),
            column<&Spell::exclude_caster_aura_spell>("ExcludeCasterAuraSpell").nullable(),
            column<&Spell::exclude_target_aura_spell>("ExcludeTargetAuraSpell").nullable(),
            column<&Spell::casting_time_index>("CastingTimeIndex"), column<&Spell::recovery_time>("RecoveryTime"),
            column<&Spell::category_recovery_time>("CategoryRecoveryTime"), column<&Spell::interrupt_flags>("InterruptFlags"),
            column<&Spell::aura_interrupt_flags>("AuraInterruptFlags"),
            column<&Spell::channel_interrupt_flags>("ChannelInterruptFlags"), column<&Spell::proc_type_mask>("ProcTypeMask"),
            column<&Spell::proc_chance>("ProcChance"), column<&Spell::proc_charges>("ProcCharges"),
            column<&Spell::max_level>("MaxLevel"), column<&Spell::base_level>("BaseLevel"),
            column<&Spell::spell_level>("SpellLevel"), column<&Spell::duration_index>("DurationIndex"),
            column<&Spell::power_type>("PowerType"), column<&Spell::mana_cost>("ManaCost"),
            column<&Spell::mana_cost_per_level>("ManaCostPerLevel"), column<&Spell::mana_per_second>("ManaPerSecond"),
            column<&Spell::mana_per_second_per_level>("ManaPerSecondPerLevel"), column<&Spell::mana_cost_pct>("ManaCostPct"),
            column<&Spell::range_index>("RangeIndex"), column<&Spell::speed>("Speed"),
            column<&Spell::modal_next_spell>("ModalNextSpell"), column<&Spell::cumulative_aura>("CumulativeAura"),
            column<&Spell::totem>("Totem"), column<&Spell::reagent>("Reagent"), column<&Spell::reagent_count>("ReagentCount"),
            column<&Spell::equipped_item_class>("EquippedItemClass"),
            column<&Spell::equipped_item_subclass>("EquippedItemSubclass"),
            column<&Spell::equipped_item_inv_types>("EquippedItemInvTypes"), column<&Spell::effect>("Effect"),
            column<&Spell::effect_die_sides>("EffectDieSides"), column<&Spell::effect_base_dice>("EffectBaseDice").nullable(),
            column<&Spell::effect_dice_per_level>("EffectDicePerLevel").nullable(),
            column<&Spell::effect_real_points_per_level>("EffectRealPointsPerLevel"),
            column<&Spell::effect_base_points>("EffectBasePoints"), column<&Spell::effect_mechanic>("EffectMechanic"),
            column<&Spell::implicit_target_a>("ImplicitTargetA"), column<&Spell::implicit_target_b>("ImplicitTargetB"),
            column<&Spell::effect_radius_index>("EffectRadiusIndex"), column<&Spell::effect_aura>("EffectAura"),
            column<&Spell::effect_aura_period>("EffectAuraPeriod"), column<&Spell::effect_amplitude>("EffectAmplitude"),
            column<&Spell::effect_chain_targets>("EffectChainTargets"), column<&Spell::effect_item_type>("EffectItemType"),
            column<&Spell::effect_misc_value>("EffectMiscValue"),
            column<&Spell::effect_misc_value_b>("EffectMiscValueB").nullable(),
            column<&Spell::effect_trigger_spell>("EffectTriggerSpell"),
            column<&Spell::effect_points_per_combo>("EffectPointsPerCombo"),
            column<&Spell::effect_spell_class_mask_a>("EffectSpellClassMaskA").nullable(),
            column<&Spell::effect_spell_class_mask_b>("EffectSpellClassMaskB").nullable(),
            column<&Spell::effect_spell_class_mask_c>("EffectSpellClassMaskC").nullable(),
            column<&Spell::effect_chain_amplitude>("EffectChainAmplitude"),
            column<&Spell::effect_bonus_coefficient>("EffectBonusCoefficient").nullable(),
            column<&Spell::spell_visual>("SpellVisualID"), column<&Spell::spell_icon>("SpellIconID"),
            column<&Spell::spell_priority>("SpellPriority"), column<&Spell::start_recovery_category>("StartRecoveryCategory"),
            column<&Spell::start_recovery_time>("StartRecoveryTime"), column<&Spell::max_target_level>("MaxTargetLevel"),
            column<&Spell::spell_class_set>("SpellClassSet"), column<&Spell::spell_class_mask>("SpellClassMask").nullable(),
            column<&Spell::max_targets>("MaxTargets"), column<&Spell::defense_type>("DefenseType"),
            column<&Spell::prevention_type>("PreventionType"), column<&Spell::min_faction>("MinFactionID"),
            column<&Spell::min_reputation>("MinReputation"), column<&Spell::required_aura_vision>("RequiredAuraVision"),
            column<&Spell::required_totem_category>("RequiredTotemCategoryID").nullable(),
            column<&Spell::required_areas>("RequiredAreasID").nullable(), column<&Spell::rune_cost>("RuneCostID").nullable(),
            column<&Spell::difficulty>("Difficulty").nullable());
    }
};

} // namespace cm::gamedata
