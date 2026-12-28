// SPDX-License-Identifier: MIT
// The items: their looks, their enchantments, what they cost.
#include "extract/db/tables/Fields.h"

namespace cm::extract::db
{

using namespace fields;

namespace
{

constexpr Field item_display_info[] = {
    string("ModelName", 1).times(2), // the left and right shoulders; one for the others
    string("ModelTexture", 3).times(2),
    string("InventoryIcon", 5).times(1, 2, 2),
    // On who wears it: upper and lower arm, hand, upper and lower torso, upper and lower leg, foot.
    string("Texture", 14, 15, 15).times(8),
};

constexpr Field item_set[] = {
    text("Name_lang", 1),
    u32("ItemID", 10, 18, 18).times(17),
    u32("SetSpellID", 27, 35, 35).times(8),
    u32("SetThreshold", 35, 43, 43).times(8), // the pieces to wear for each of these spells
    u32("RequiredSkill", 43, 51, 51),
    u32("RequiredSkillRank", 44, 52, 52),
};

constexpr Field item_extended_cost[] = {
    u32("HonorPoints", none, 1, 1),
    u32("ArenaPoints", none, 2, 2),
    u32("ArenaBracket", none, none, 3),
    u32("ItemID", none, 3, 4).times(5),
    u32("ItemCount", none, 8, 9).times(5),
    u32("RequiredArenaRating", none, 13, 14),
    u32("ItemPurchaseGroup", none, none, 15),
};

constexpr Field item_random_properties[] = {
    string("Name", 1), // in English in every client
    u32("Enchantment", 2).times(5),
    text("Name_lang", 7), // "of the Boar"
};

constexpr Field item_random_suffix[] = {
    text("Name_lang", none, 1, 1),
    string("InternalName", none, 18, 18),
    u32("Enchantment", none, 19, 19).times(0, 3, 5),
    u32("AllocationPct", none, 22, 24).times(0, 3, 5), // ten thousandths of the points of RandPropPoints
};

// By item level: what each of the five kinds of slots has to share out.
constexpr Field rand_prop_points[] = {
    u32("Epic", none, 1, 1).times(5),
    u32("Superior", none, 6, 6).times(5),
    u32("Good", none, 11, 11).times(5),
};

constexpr Field spell_item_enchantment[] = {
    u32("Charges", none, none, 1),
    u32("Effect", 1, 1, 2).times(3),
    i32("EffectPointsMin", 4, 4, 5).times(3),
    i32("EffectPointsMax", 7, 7, 8).times(3),
    u32("EffectArg", 10, 10, 11).times(3), // a spell, a stat, a school
    text("Name_lang", 13, 13, 14),
    u32("Flags", 23, 31, 32),
    u32("Src_itemID", none, 32, 33), // its gem
    u32("Condition_ID", none, 33, 34),
    u32("RequiredSkillID", none, none, 35),
    u32("RequiredSkillRank", none, none, 36),
    u32("MinLevel", none, none, 37),
};

constexpr Field durability_costs[] = { // by item level
    u32("WeaponSubClassCost", 1).times(21),
    u32("ArmorSubClassCost", 22).times(8),
};

constexpr Field durability_quality[] = {real("Data", 1)};

constexpr Field item[] = {
    u32("ClassID", none, none, 1),
    u32("SubclassID", none, none, 2),
    i32("Sound_override_subclassID", none, none, 3),
    i32("Material", none, none, 4),
    u32("DisplayInfoID", none, 1, 5),
    u32("InventoryType", none, 2, 6),
    u32("SheatheType", none, 3, 7),
};
constexpr Field item_class[] = {u32("SubclassMapID", 1), u32("Flags", 2), text("ClassName_lang", 3)}; // 1: a weapon
constexpr Field item_sub_class[] = {
    i32("ClassID", 0),
    i32("SubClassID", 1),
    i32("PrerequisiteProficiency", 2),
    i32("PostrequisiteProficiency", 3),
    u32("Flags", 4),
    u32("DisplayFlags", 5),
    text("DisplayName_lang", 10),
    text("VerboseName_lang", 19, 27, 27), // "One-Handed Axes"
};
constexpr Field item_sub_class_mask[] = {u32("ClassID", 0), u32("Mask", 1), text("Name_lang", 2)}; // "Melee Weapon"
constexpr Field item_bag_family[] = {text("Name_lang", 1)};
constexpr Field item_pet_food[] = {text("Name_lang", 1)};
constexpr Field item_limit_category[] = {text("Name_lang", 1), u32("Quantity", 18), u32("Flags", 19)}; // 1: as many worn, not had
constexpr Field item_cond_ext_costs[] = {u32("CondExtendedCost", 1), u32("ItemExtendedCostEntry", 2), u32("ArenaSeason", 3)};
constexpr Field item_purchase_group[] = {u32("ItemID", 1).times(8), text("Name_lang", 9)};
constexpr Field gem_properties[] = {
    u32("Enchant_ID", 1),
    u32("Maxcount_inv", 2),
    u32("Maxcount_item", 3),
    u32("Type", 4), // a mask of colours: 1: meta, 2: red, 4: yellow, 8: blue
};
// Up to five comparisons of the gems worn: so many of a colour, less or more than so many, or than those of another.
constexpr Field spell_item_enchantment_condition[] = {
    byte("Lt_operandType", 4).times(5),
    at_byte(Kind::u32, "Lt_operand", 9).times(5),
    byte("Operator", 29).times(5),
    byte("Rt_operandType", 34).times(5),
    at_byte(Kind::u32, "Rt_operand", 39).times(5),
    byte("Logic", 59).times(5),
};
// Of the items that follow the level of who wears them.
constexpr Field scaling_stat_distribution[] = {
    i32("StatID", 1).times(10), // -1: none
    u32("Bonus", 11).times(10), // ten thousandths of the budget of ScalingStatValues
    u32("Maxlevel", 21),
};
constexpr Field scaling_stat_values[] = {
    u32("Charlevel", 1),
    u32("ShoulderBudget", 2),
    u32("TrinketBudget", 3),
    u32("WeaponBudget1H", 4),
    u32("RangedBudget", 5),
    u32("ClothShoulderArmor", 6),
    u32("LeatherShoulderArmor", 7),
    u32("MailShoulderArmor", 8),
    u32("PlateShoulderArmor", 9),
    u32("WeaponDPS1H", 10),
    u32("WeaponDPS2H", 11),
    u32("SpellcasterDPS1H", 12),
    u32("SpellcasterDPS2H", 13),
    u32("RangedDPS", 14),
    u32("WandDPS", 15),
    u32("SpellPower", 16),
    u32("PrimaryBudget", 17),
    u32("TertiaryBudget", 18),
    u32("ClothCloakArmor", 19),
    u32("ClothChestArmor", 20),
    u32("LeatherChestArmor", 21),
    u32("MailChestArmor", 22),
    u32("PlateChestArmor", 23),
};

constexpr TableSpec all[] = {
    {"dbc_item_display_info", "ItemDisplayInfo", {92, 100, 100}, item_display_info},
    {"dbc_item_set", "ItemSet", {180, 212, 212}, item_set},
    {"dbc_item_extended_cost", "ItemExtendedCost", {none, 56, 64}, item_extended_cost},
    {"dbc_item_random_properties", "ItemRandomProperties", {64, 96, 96}, item_random_properties},
    {"dbc_item_random_suffix", "ItemRandomSuffix", {none, 100, 116}, item_random_suffix},
    {"dbc_rand_prop_points", "RandPropPoints", {none, 64, 64}, rand_prop_points},
    {"dbc_spell_item_enchantment", "SpellItemEnchantment", {96, 136, 152}, spell_item_enchantment},
    {"dbc_durability_costs", "DurabilityCosts", {120, 120, 120}, durability_costs},
    {"dbc_durability_quality", "DurabilityQuality", {8, 8, 8}, durability_quality},
    {"dbc_item", "Item", {none, 16, 32}, item},
    {"dbc_item_class", "ItemClass", {48, 80, 80}, item_class},
    {"dbc_item_sub_class", "ItemSubClass", {112, 176, 176}, item_sub_class, 0, Ids::row_number},
    {"dbc_item_sub_class_mask", "ItemSubClassMask", {44, 76, 76}, item_sub_class_mask, 0, Ids::row_number},
    {"dbc_item_bag_family", "ItemBagFamily", {40, 72, 72}, item_bag_family},
    {"dbc_item_pet_food", "ItemPetFood", {40, 72, 72}, item_pet_food},
    {"dbc_item_limit_category", "ItemLimitCategory", {none, none, 80}, item_limit_category},
    {"dbc_item_cond_ext_costs", "ItemCondExtCosts", {none, 16, 16}, item_cond_ext_costs},
    {"dbc_item_purchase_group", "ItemPurchaseGroup", {none, none, 104}, item_purchase_group},
    {"dbc_gem_properties", "GemProperties", {none, 20, 20}, gem_properties},
    {"dbc_spell_item_enchantment_condition", "SpellItemEnchantmentCondition", {none, 64, 64}, spell_item_enchantment_condition, 20},
    {"dbc_scaling_stat_distribution", "ScalingStatDistribution", {none, none, 88}, scaling_stat_distribution},
    {"dbc_scaling_stat_values", "ScalingStatValues", {none, none, 96}, scaling_stat_values},
};

} // namespace

std::span<const TableSpec> items() noexcept
{
    return all;
}

} // namespace cm::extract::db
