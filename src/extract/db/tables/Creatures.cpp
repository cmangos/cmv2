// SPDX-License-Identifier: MIT
// The creatures, and the factions.
#include "extract/db/tables/Fields.h"

namespace cm::extract::db
{

using namespace fields;

namespace
{

constexpr Field creature_type[] = {text("Name_lang", 1), u32("Flags", 10, 18, 18)};

constexpr Field creature_display_info[] = {
    u32("ModelID", 1),
    u32("ExtendedDisplayInfoID", 3), // a character's face and clothes
    real("CreatureModelScale", 4),
    u32("CreatureModelAlpha", 5), // 0 to 255
    string("TextureVariation", 6).times(3),
    i32("SizeClass", 9, 10, 10), // -1: the model's
    u32("BloodID", 10, 11, 11),
    u32("NPCSoundID", 11, 12, 12),
};

constexpr Field creature_model_data[] = {
    u32("Flags", 1),
    string("ModelName", 2),
    u32("SizeClass", 3),
    real("ModelScale", 4),
    i32("BloodID", 5),
    real("CollisionWidth", 14),
    real("CollisionHeight", 15),
    real("MountHeight", none, 16, 16),
    real("GeoBoxMin", none, 17, 17).times(3),
    real("GeoBoxMax", none, 20, 20).times(3),
};

constexpr Field faction[] = {
    i32("ReputationIndex", 1), // -1: no reputation
    // What a character begins with: that of the first of the four whose masks have its race and its class.
    u32("ReputationRaceMask", 2).times(4),
    u32("ReputationClassMask", 6).times(4),
    i32("ReputationBase", 10).times(4),
    u32("ReputationFlags", 14).times(4),
    u32("ParentFactionID", 18),
    // What is won with one goes to the parent's others too: the share taken, the share given; the last rank for each.
    real("ParentFactionMod", none, none, 19).times(2),
    i32("ParentFactionCap", none, none, 21).times(2),
    text("Name_lang", 19, 19, 23),
    text("Description_lang", 28, 36, 40),
};

constexpr Field faction_template[] = {
    u32("Faction", 1),
    u32("Flags", 2),
    u32("FactionGroup", 3), // 1: players, 2: Alliance, 4: Horde, 8: monsters
    u32("FriendGroup", 4),
    u32("EnemyGroup", 5),
    u32("Enemies", 6).times(4),
    u32("Friend", 10).times(4),
};

constexpr Field creature_display_info_extra[] = {
    u32("DisplayRaceID", 1),
    u32("DisplaySexID", 2),
    u32("SkinID", 3),
    u32("FaceID", 4),
    u32("HairStyleID", 5),
    u32("HairColorID", 6),
    u32("FacialHairID", 7),
    u32("NPCItemDisplay", 8).times(10, 11, 11), // helm, shoulders, shirt, chest, belt, legs, boots, wrists, gloves, tabard, cape
    u32("Flags", none, 19, 19),
};
constexpr Field creature_family[] = {
    real("MinScale", 1), // at MinScaleLevel, and up to MaxScale at MaxScaleLevel
    u32("MinScaleLevel", 2),
    real("MaxScale", 3),
    u32("MaxScaleLevel", 4),
    u32("SkillLine", 5).times(2),
    u32("PetFoodMask", 7), // 1 << (ItemPetFood - 1)
    i32("PetTalentType", none, none, 8), // 0: ferocity, 1: tenacity, 2: cunning; -1: none
    i32("CategoryEnumID", none, none, 9),
    text("Name_lang", 8, 8, 10),
    string("IconFile", 17, 25, 27),
};
constexpr Field creature_spell_data[] = {u32("Spells", 1).times(4), u32("Availability", 5).times(4)}; // a pet's bar
constexpr Field pet_loyalty[] = {text("Name_lang", 1)};
constexpr Field pet_personality[] = {
    text("Name_lang", 1),
    // Unhappy, content, happy: from how much, what its blows are worth, the loyalty it wins or loses.
    u32("HappinessThreshold", 10, 18, 18).times(3),
    real("HappinessDamage", 13, 21, 21).times(3),
    real("LoyaltyRate", 16, 24, none).times(3), // -10, 5, 20
};
constexpr Field faction_group[] = {u32("MaskID", 1), string("InternalName", 2), text("Name_lang", 3)};
constexpr Field vehicle[] = {
    u32("Flags", 1),
    real("TurnSpeed", 2),
    real("PitchSpeed", 3),
    real("PitchMin", 4),
    real("PitchMax", 5),
    u32("SeatID", 6).times(8), // of VehicleSeat
    real("FacingLimitRight", 18),
    real("FacingLimitLeft", 19),
    i32("PowerDisplayID", 37).times(3),
};
constexpr Field vehicle_seat[] = {
    u32("Flags", 1),
    i32("AttachmentID", 2),
    real("AttachmentOffset", 3).times(3),
    real("EnterPreDelay", 6),
    real("EnterSpeed", 7),
    real("EnterGravity", 8),
    real("EnterMinDuration", 9),
    real("EnterMaxDuration", 10),
    real("EnterMinArcHeight", 11),
    real("EnterMaxArcHeight", 12),
    real("ExitPreDelay", 19),
    real("ExitSpeed", 20),
    real("ExitGravity", 21),
    real("ExitMinDuration", 22),
    real("ExitMaxDuration", 23),
    real("ExitMinArcHeight", 24),
    real("ExitMaxArcHeight", 25),
    real("PassengerYaw", 29),
    real("PassengerPitch", 30),
    real("PassengerRoll", 31),
    i32("PassengerAttachmentID", 32),
    u32("FlagsB", 45),
};
constexpr Field power_display[] = {u32("ActualType", 1), string("GlobalStringBaseTag", 2)}; // of a vehicle: "POWER_TYPE_HEAT"

constexpr TableSpec all[] = {
    {"dbc_creature_type", "CreatureType", {44, 76, 76}, creature_type},
    {"dbc_creature_display_info", "CreatureDisplayInfo", {48, 56, 64}, creature_display_info},
    {"dbc_creature_model_data", "CreatureModelData", {64, 96, 112}, creature_model_data},
    {"dbc_faction", "Faction", {148, 212, 228}, faction},
    {"dbc_faction_template", "FactionTemplate", {56, 56, 56}, faction_template},
    {"dbc_creature_display_info_extra", "CreatureDisplayInfoExtra", {76, 84, 84}, creature_display_info_extra},
    {"dbc_creature_family", "CreatureFamily", {72, 104, 112}, creature_family},
    {"dbc_creature_spell_data", "CreatureSpellData", {36, 36, 36}, creature_spell_data},
    {"dbc_pet_loyalty", "PetLoyalty", {40, 72, none}, pet_loyalty},
    {"dbc_pet_personality", "PetPersonality", {76, 108, 96}, pet_personality},
    {"dbc_faction_group", "FactionGroup", {48, 80, 80}, faction_group},
    {"dbc_vehicle", "Vehicle", {none, none, 160}, vehicle},
    {"dbc_vehicle_seat", "VehicleSeat", {none, none, 232}, vehicle_seat},
    {"dbc_power_display", "PowerDisplay", {none, none, 15}, power_display, 3},
};

} // namespace

std::span<const TableSpec> creatures() noexcept
{
    return all;
}

} // namespace cm::extract::db
