// SPDX-License-Identifier: MIT
// The spells, and what they refer to.
#include "extract/db/tables/Fields.h"

namespace cm::extract::db
{

using namespace fields;

namespace
{

constexpr Field spell[] = {
    u32("School", 1, none, none), // its number; SchoolMask after
    u32("SchoolMask", none, 215, 225), // 1 << its number
    u32("Category", 2, 1, 1),
    u32("CastUI", 3, 2, none),
    u32("DispelType", 4, 3, 2),
    u32("Mechanic", 5, 4, 3),
    u32("Attributes", 6, 5, 4),
    u32("AttributesEx", 7, 6, 5),
    u32("AttributesExB", 8, 7, 6),
    u32("AttributesExC", 9, 8, 7),
    u32("AttributesExD", 10, 9, 8),
    u32("AttributesExE", none, 10, 9),
    u32("AttributesExF", none, 11, 10),
    u32("AttributesExG", none, none, 11),
    u32("ShapeshiftMask", 11, 12, 12).times(1, 1, 2), // 1 << (form - 1)
    u32("ShapeshiftExclude", 12, 13, 14).times(1, 1, 2),
    u32("Targets", 13, 14, 16),
    u32("TargetCreatureType", 14, 15, 17), // 1 << (type - 1)
    u32("RequiresSpellFocus", 15, 16, 18),
    u32("FacingCasterFlags", none, 17, 19),
    u32("CasterAuraState", 16, 18, 20),
    u32("TargetAuraState", 17, 19, 21),
    u32("ExcludeCasterAuraState", none, 20, 22),
    u32("ExcludeTargetAuraState", none, 21, 23),
    u32("CasterAuraSpell", none, none, 24),
    u32("TargetAuraSpell", none, none, 25),
    u32("ExcludeCasterAuraSpell", none, none, 26),
    u32("ExcludeTargetAuraSpell", none, none, 27),
    u32("CastingTimeIndex", 18, 22, 28), // of SpellCastTimes
    u32("RecoveryTime", 19, 23, 29), // milliseconds
    u32("CategoryRecoveryTime", 20, 24, 30),
    u32("InterruptFlags", 21, 25, 31),
    u32("AuraInterruptFlags", 22, 26, 32),
    u32("ChannelInterruptFlags", 23, 27, 33),
    u32("ProcTypeMask", 24, 28, 34),
    u32("ProcChance", 25, 29, 35),
    u32("ProcCharges", 26, 30, 36),
    u32("MaxLevel", 27, 31, 37),
    u32("BaseLevel", 28, 32, 38),
    u32("SpellLevel", 29, 33, 39),
    u32("DurationIndex", 30, 34, 40), // of SpellDuration
    i32("PowerType", 31, 35, 41), // -2: health
    u32("ManaCost", 32, 36, 42), // of the power it takes: rage and runic power by tenths
    u32("ManaCostPerLevel", 33, 37, 43),
    u32("ManaPerSecond", 34, 38, 44),
    u32("ManaPerSecondPerLevel", 35, 39, 45),
    u32("ManaCostPct", 156, 195, 204), // of the base mana, on top of ManaCost
    u32("RangeIndex", 36, 40, 46), // of SpellRange
    real("Speed", 37, 41, 47), // of its missile, yards a second
    u32("ModalNextSpell", 38, 42, 48),
    u32("CumulativeAura", 39, 43, 49), // how many times it stacks
    u32("Totem", 40, 44, 50).times(2), // items to have, not used up
    i32("Reagent", 42, 46, 52).times(8),
    i32("ReagentCount", 50, 54, 60).times(8),
    i32("EquippedItemClass", 58, 62, 68), // -1: any
    i32("EquippedItemSubclass", 59, 63, 69), // a mask; -1: any
    u32("EquippedItemInvTypes", 60, 64, 70),
    // The three effects. Their points: EffectBasePoints + EffectBaseDice to EffectBasePoints + EffectBaseDice *
    // EffectDieSides; 3.3.5a has no EffectBaseDice, it is 1.
    u32("Effect", 61, 65, 71).times(3),
    i32("EffectDieSides", 64, 68, 74).times(3),
    i32("EffectBaseDice", 67, 71, none).times(3),
    i32("EffectDicePerLevel", 70, 74, none).times(3),
    real("EffectRealPointsPerLevel", 73, 77, 77).times(3),
    i32("EffectBasePoints", 76, 80, 80).times(3),
    u32("EffectMechanic", 79, 83, 83).times(3),
    u32("ImplicitTargetA", 82, 86, 86).times(3),
    u32("ImplicitTargetB", 85, 89, 89).times(3),
    u32("EffectRadiusIndex", 88, 92, 92).times(3), // of SpellRadius
    u32("EffectAura", 91, 95, 95).times(3),
    u32("EffectAuraPeriod", 94, 98, 98).times(3), // milliseconds between two ticks
    real("EffectAmplitude", 97, 101, 101).times(3), // a factor: mana for health, threat...
    u32("EffectChainTargets", 100, 104, 104).times(3),
    // An item. For an aura that changes other spells (107, 108) in 1.12.1 and 2.4.3: which ones, as SpellClassMask_0; what
    // EffectSpellClassMask is after.
    u32("EffectItemType", 103, 107, 107).times(3),
    i32("EffectMiscValue", 106, 110, 110).times(3),
    i32("EffectMiscValueB", none, 113, 113).times(3),
    i32("EffectTriggerSpell", 109, 116, 116).times(3), // -1: none
    real("EffectPointsPerCombo", 112, 119, 119).times(3),
    u32("EffectSpellClassMaskA", none, none, 122).times(3), // three words for the first effect, B for the second, C
    u32("EffectSpellClassMaskB", none, none, 125).times(3),
    u32("EffectSpellClassMaskC", none, none, 128).times(3),
    real("EffectChainAmplitude", 167, 206, 216).times(3), // what is left at each jump
    real("EffectBonusCoefficient", none, none, 229).times(3),
    u32("SpellVisualID", 115, 122, 131).times(2), // none: nobody else is told of the cast
    u32("SpellIconID", 117, 124, 133),
    u32("SpellPriority", 119, 126, 135), // which of two auras that change the same spell comes first
    text("Name_lang", 120, 127, 136),
    text("NameSubtext_lang", 129, 144, 153), // "Rank 2", "Passive"...
    text("Description_lang", 138, 161, 170),
    text("AuraDescription_lang", 147, 178, 187),
    u32("StartRecoveryCategory", 157, 196, 205), // the global cooldown
    u32("StartRecoveryTime", 158, 197, 206),
    u32("MaxTargetLevel", 159, 198, 207),
    u32("SpellClassSet", 160, 199, 208), // its family, as in ChrClasses
    u32("SpellClassMask", 161, 200, 209).times(2, 2, 3), // which of the family
    u32("MaxTargets", 163, 202, 212),
    u32("DefenseType", 164, 203, 213), // 1: magic, 2: melee, 3: ranged
    u32("PreventionType", 165, 204, 214), // 1: silence, 2: pacify
    u32("MinFactionID", 170, 209, 219),
    u32("MinReputation", 171, 210, 220),
    u32("RequiredAuraVision", 172, 211, 221),
    u32("RequiredTotemCategoryID", none, 212, 222).times(2),
    i32("RequiredAreasID", none, 214, 224), // an area; in 3.3.5a, an AreaGroup
    u32("RuneCostID", none, none, 226),
    u32("Difficulty", none, none, 233), // of SpellDifficulty
};

constexpr Field spell_icon[] = {string("TextureFilename", 1)};

constexpr Field spell_cast_times[] = {i32("Base", 1), i32("PerLevel", 2), i32("Minimum", 3)}; // milliseconds

constexpr Field spell_duration[] = {i32("Duration", 1), i32("DurationPerLevel", 2), i32("MaxDuration", 3)}; // the same

constexpr Field spell_radius[] = {real("Radius", 1), real("RadiusPerLevel", 2), real("RadiusMax", 3)};

constexpr Field spell_range[] = {
    real("RangeMin", 1).times(1, 1, 2), // on an enemy, on a friend; before 3.3.5a one for both
    real("RangeMax", 2, 2, 3).times(1, 1, 2),
    u32("Flags", 3, 3, 5), // 1: melee; 2: ranged weapon
    text("DisplayName_lang", 4, 4, 6),
    text("DisplayNameShort_lang", 13, 21, 23),
};

constexpr Field spell_dispel_type[] = {
    text("Name_lang", 1),
    u32("Mask", 10, 18, 18), // several types in one: 1 << each. In 1.12.1, it is what ImmunityPossible is after
    u32("ImmunityPossible", none, 19, 19),
    string("InternalName", 11, 20, 20),
};

constexpr Field spell_mechanic[] = {text("StateName_lang", 1)};

constexpr Field spell_category[] = {u32("Flags", 1)};
constexpr Field spell_difficulty[] = {i32("DifficultySpellID", 1).times(4)}; // by difficulty; 0 or -1: none
constexpr Field spell_focus_object[] = {text("Name_lang", 1)}; // "Anvil", to be near
constexpr Field spell_rune_cost[] = {u32("Blood", 1), u32("Unholy", 2), u32("Frost", 3), u32("RunicPower", 4)}; // the last: won
constexpr Field spell_shapeshift_form[] = {
    u32("BonusActionBar", 1),
    text("Name_lang", 2),
    u32("Flags", 11, 19, 19),
    i32("CreatureType", 12, 20, 20), // -1: that of its race
    u32("CombatRoundTime", none, 22, 22), // milliseconds between two blows; 0: its weapon's
    u32("CreatureDisplayID", none, 23, 23).times(4),
    u32("PresetSpellID", none, 27, 27).times(8), // those it has while it lasts
};
constexpr Field override_spell_data[] = {u32("Spells", 1).times(10), u32("Flags", 11)}; // in place of the action bar
constexpr Field summon_properties[] = {
    u32("Control", 1),
    u32("Faction", 2),
    u32("Title", 3), // 1: a pet, 2: a guardian, 3: a minion, 4: a totem, 5: a companion...
    i32("Slot", 4), // of the totem; -1: any
    u32("Flags", 5),
};
constexpr Field totem_category[] = {text("Name_lang", 1), u32("TotemCategoryType", 18), u32("TotemCategoryMask", 19)};
constexpr Field resistances[] = {u32("Flags", 1), text("Name_lang", 3)}; // the schools

constexpr TableSpec all[] = {
    {"dbc_spell", "Spell", {692, 864, 936}, spell},
    {"dbc_spell_icon", "SpellIcon", {8, 8, 8}, spell_icon},
    {"dbc_spell_cast_times", "SpellCastTimes", {16, 16, 16}, spell_cast_times},
    {"dbc_spell_duration", "SpellDuration", {16, 16, 16}, spell_duration},
    {"dbc_spell_radius", "SpellRadius", {16, 16, 16}, spell_radius},
    {"dbc_spell_range", "SpellRange", {88, 152, 160}, spell_range},
    {"dbc_spell_dispel_type", "SpellDispelType", {48, 84, 84}, spell_dispel_type},
    {"dbc_spell_mechanic", "SpellMechanic", {40, 72, 72}, spell_mechanic},
    {"dbc_spell_category", "SpellCategory", {8, 8, 8}, spell_category},
    {"dbc_spell_difficulty", "SpellDifficulty", {none, none, 20}, spell_difficulty},
    {"dbc_spell_focus_object", "SpellFocusObject", {40, 72, 72}, spell_focus_object},
    {"dbc_spell_rune_cost", "SpellRuneCost", {none, none, 20}, spell_rune_cost},
    {"dbc_spell_shapeshift_form", "SpellShapeshiftForm", {56, 140, 140}, spell_shapeshift_form},
    {"dbc_override_spell_data", "OverrideSpellData", {none, none, 48}, override_spell_data},
    {"dbc_summon_properties", "SummonProperties", {none, 24, 24}, summon_properties},
    {"dbc_totem_category", "TotemCategory", {none, 80, 80}, totem_category},
    {"dbc_resistances", "Resistances", {48, 80, 80}, resistances},
};

} // namespace

std::span<const TableSpec> spells() noexcept
{
    return all;
}

} // namespace cm::extract::db
