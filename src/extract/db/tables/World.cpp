// SPDX-License-Identifier: MIT
// The world: its maps and their areas, what is painted of them, what stands and moves there.
#include "extract/db/tables/Fields.h"

namespace cm::extract::db
{

using namespace fields;

namespace
{

constexpr Field map[] = {
    string("Directory", 1),
    u32("InstanceType", 2), // 0: world, 1: dungeon, 2: raid, 3: battleground, 4: arena
    u32("MapType", 3, 3, 4), // 1: a battleground, not an arena
    text("MapName_lang", 4, 4, 5),
    u32("MinLevel", 13, 21, none),
    u32("MaxLevel", 14, 22, none),
    u32("MaxPlayers", 15, 23, 65), // a battleground's, of a side; in 3.3.5a, a dungeon's or a raid's
    u32("ParentMapID", 19, none, none), // not a map: what AreaTableID is after
    u32("AreaTableID", none, 27, 22), // the area all of it is in; 0: its own areas tell
    // Of a battleground; 2.4.3 has them in BattlemasterList too, and goes by those.
    u32("LevelsPerBracket", 39, 63, none), // 10: from MinLevel, 10 levels play together, then the 10 after; 0: no brackets
    u32("GroupsAllowed", 40, 64, none), // whether a group may join as one: not in Alterac Valley
    i32("CorpseMapID", none, 117, 59), // where the ghost of who died in it comes back; -1: nowhere
    real("Corpse", none, 118, 60).times(2),
    u32("ResetTimeRaid", none, 120, none), // seconds, at the normal difficulty; in 3.3.5a, RaidDuration of MapDifficulty
    u32("ResetTimeHeroic", none, 121, none),
    u32("RaidOffset", none, none, 64), // seconds
    i32("TimeOfDayOverride", none, 123, 62), // minutes; -1: that of the realm
    u32("ExpansionID", none, 124, 63),
    u32("Flags", none, none, 3),
};

constexpr Field map_difficulty[] = {
    u32("MapID", none, none, 1),
    u32("Difficulty", none, none, 2),
    text("Message_lang", none, none, 3), // to who may not enter
    u32("RaidDuration", none, none, 20), // seconds until it is empty again; 0: never kept
    u32("MaxPlayers", none, none, 21),
    string("Difficultystring", none, none, 22), // "RAID_DIFFICULTY_10PLAYER"
};

constexpr Field area_table[] = {
    u32("ContinentID", 1),
    u32("ParentAreaID", 2),
    u32("AreaBit", 3), // among the explored
    u32("Flags", 4),
    i32("ExplorationLevel", 10), // -1: known without going there
    text("AreaName_lang", 11),
    u32("FactionGroupMask", 20, 28, 28), // 2: Alliance, 4: Horde
    u32("LiquidTypeID", 21, 29, 29).times(4), // in place of the usual water, ocean, magma, slime
    real("MinElevation", none, 33, 33),
    real("Ambient_multiplier", none, 34, 34),
    u32("LightID", none, none, 35),
};

constexpr Field area_trigger[] = {
    u32("ContinentID", 1),
    real("Pos", 2).times(3),
    real("Radius", 5), // 0: a box
    real("Box_length", 6),
    real("Box_width", 7),
    real("Box_height", 8),
    real("Box_yaw", 9),
};

constexpr Field world_map_area[] = {
    u32("MapID", 1),
    u32("AreaID", 2), // 0: a continent
    string("AreaName", 3), // of its files
    real("LocLeft", 4), // its edges in the world: y, y, x, x
    real("LocRight", 5),
    real("LocTop", 6),
    real("LocBottom", 7),
    i32("DisplayMapID", none, 8, 8), // -1: MapID
    i32("DefaultDungeonFloor", none, none, 9),
    u32("ParentWorldMapID", none, none, 10),
};

constexpr Field world_map_overlay[] = {
    u32("MapAreaID", 1), // of WorldMapArea
    u32("AreaID", 2).times(4), // shown once one of them is explored
    u32("MapPointX", 6),
    u32("MapPointY", 7),
    string("TextureName", 8),
    u32("TextureWidth", 9),
    u32("TextureHeight", 10),
    u32("OffsetX", 11),
    u32("OffsetY", 12),
    u32("HitRectTop", 13),
    u32("HitRectLeft", 14),
    u32("HitRectBottom", 15),
    u32("HitRectRight", 16),
};

constexpr Field game_object_display_info[] = {
    string("ModelName", 1),
    real("GeoBoxMin", none, 12, 12).times(3),
    real("GeoBoxMax", none, 15, 15).times(3),
};

constexpr Field lock[] = {
    u32("Type", 1).times(8), // 1: an item, 2: a LockType
    u32("Index", 9).times(8), // which
    u32("Skill", 17).times(8), // the rank it takes
    u32("Action", 25).times(8),
};

constexpr Field transport_animation[] = {
    u32("TransportID", 1), // a game object
    u32("TimeIndex", 2), // milliseconds
    real("Pos", 3).times(3), // from where it is
};

constexpr Field area_group[] = {u32("AreaID", 1).times(6), u32("NextAreaID", 7)}; // the next: a row of AreaGroup, for more
constexpr Field wmo_area_table[] = { // what the insides of a building are called
    u32("WMOID", 1),
    u32("NameSetID", 2),
    i32("WMOGroupID", 3), // -1: all of it
    u32("Flags", 9),
    u32("AreaTableID", 10),
    text("AreaName_lang", 11),
};
constexpr Field world_safe_locs[] = {u32("Continent", 1), real("Loc", 2).times(3), text("AreaName_lang", 5)}; // graveyards
constexpr Field liquid_type[] = {
    string("Name", 1),
    u32("Flags", 2), // 1: ripples, 2: splashes, and more in 3.3.5a; so before it 0 is magma, 2 slime, 3 water
    u32("SoundBank", none, none, 3), // 0: water, 1: ocean, 2: magma, 3: slime
    u32("SpellID", 3, 3, 5), // cast on who is in it
};
constexpr Field taxi_nodes[] = {
    u32("ContinentID", 1),
    real("Pos", 2).times(3),
    text("Name_lang", 5),
    u32("MountCreatureID", 14, 22, 22).times(2), // of the Horde, of the Alliance
};
constexpr Field taxi_path[] = {u32("FromTaxiNode", 1), u32("ToTaxiNode", 2), u32("Cost", 3)};
constexpr Field taxi_path_node[] = { // the boats and zeppelins go by them too
    u32("PathID", 1),
    u32("NodeIndex", 2),
    u32("ContinentID", 3),
    real("Loc", 4).times(3),
    u32("Flags", 7), // 1: goes to another map; 2: stops there
    u32("Delay", 8), // seconds
    u32("ArrivalEventID", none, 9, 9),
    u32("DepartureEventID", none, 10, 10),
};
constexpr Field transport_rotation[] = {u32("GameObjectsID", 1), u32("TimeIndex", 2), real("Rot", 3).times(4)};
constexpr Field game_object_art_kit[] = {string("TextureVariation", 1).times(3), string("AttachModel", 4).times(4)};
constexpr Field destructible_model_data[] = { // whole, damaged, destroyed, rebuilt
    u32("State1Wmo", 3), // of GameObjectDisplayInfo
    u32("State2Wmo", 7),
    u32("State3Wmo", 11),
};
constexpr Field lock_type[] = {text("Name_lang", 1), text("ResourceName_lang", 10, 18, 18), text("Verb_lang", 19, 35, 35)};
constexpr Field world_state_ui[] = {
    i32("MapID", 1), // -1: all
    u32("AreaID", 2),
    u32("PhaseShift", none, none, 3),
    text("String_lang", 4, 4, 5), // "Bases: %1776w"
    i32("unknown_1", 22, 38, none), // -1 in the oldest rows, 0 in the others; the client does not look at it
    u32("StateVariable", 23, 39, 39), // shown when it is not 0
    u32("Type", 24, 40, 40),
    string("ExtendedUI", 35, 59, 59), // "CAPTUREPOINT"
    u32("ExtendedUIStateVariable", 36, 60, 60).times(3),
};

// --- Instances, battlegrounds ----------------------------------------------------------------------------------

constexpr Field dungeon_encounter[] = {
    u32("MapID", 1),
    u32("Difficulty", 2),
    i32("OrderIndex", 3),
    u32("Bit", 4), // among those done
    text("Name_lang", 5),
    u32("SpellIconID", 22),
};
constexpr Field lfg_dungeons[] = {
    text("Name_lang", 1),
    u32("MinLevel", 10, 18, 18),
    u32("MaxLevel", 11, 19, 19),
    u32("Target_level", none, none, 20),
    u32("Target_level_min", none, none, 21),
    u32("Target_level_max", none, none, 22),
    i32("MapID", none, none, 23),
    u32("Difficulty", none, none, 24),
    u32("Flags", none, none, 25),
    u32("TypeID", 12, 20, 26), // 1: a dungeon, 2: a raid, 4: a zone, 5: a battleground, 6: random
    i32("Faction", 13, 21, 27), // -1: both, 0: Horde, 1: Alliance
    u32("ExpansionLevel", none, 23, 29),
    u32("Order_index", none, none, 30),
    u32("Group_ID", none, none, 31),
    text("Description_lang", none, none, 32),
};
constexpr Field lfg_dungeon_expansion[] = { // the levels of a dungeon, by the expansion of who asks
    u32("Lfg_ID", 1),
    u32("Expansion_level", 2),
    u32("Random_ID", 3),
    u32("Hard_level_min", 4),
    u32("Hard_level_max", 5),
    u32("Target_level_min", 6),
    u32("Target_level_max", 7),
};
constexpr Field lfg_dungeon_group[] = {
    text("Name_lang", 1),
    u32("Order_index", 18),
    u32("Parent_group_ID", 19),
    u32("TypeID", 20),
};
constexpr Field battlemaster_list[] = {
    i32("MapID", 1).times(8), // several: one of them by chance
    u32("InstanceType", 9), // as in Map
    u32("GroupsAllowed", none, 14, 10),
    text("Name_lang", none, 15, 11),
    u32("MaxGroupSize", none, 32, 28),
    u32("HolidayWorldState", none, none, 29),
    u32("MinLevel", none, 10, 30),
    u32("MaxLevel", none, 11, 31),
    u32("MaxPlayers", none, 12, none), // of a side
    u32("LevelsPerBracket", none, 13, none), // as in Map
};
constexpr Field pvp_difficulty[] = { // the brackets of the battlegrounds
    u32("MapID", 1),
    u32("RangeIndex", 2),
    u32("MinLevel", 3),
    u32("MaxLevel", 4),
    u32("Difficulty", 5),
};

constexpr TableSpec all[] = {
    {"dbc_map", "Map", {168, 500, 264}, map},
    {"dbc_map_difficulty", "MapDifficulty", {none, none, 92}, map_difficulty},
    {"dbc_area_table", "AreaTable", {100, 140, 144}, area_table},
    {"dbc_area_trigger", "AreaTrigger", {40, 40, 40}, area_trigger},
    {"dbc_world_map_area", "WorldMapArea", {32, 36, 44}, world_map_area},
    {"dbc_world_map_overlay", "WorldMapOverlay", {68, 68, 68}, world_map_overlay},
    {"dbc_game_object_display_info", "GameObjectDisplayInfo", {48, 72, 76}, game_object_display_info},
    {"dbc_lock", "Lock", {132, 132, 132}, lock},
    {"dbc_transport_animation", "TransportAnimation", {28, 28, 28}, transport_animation},
    {"dbc_area_group", "AreaGroup", {none, none, 32}, area_group},
    {"dbc_wmo_area_table", "WMOAreaTable", {80, 112, 112}, wmo_area_table},
    {"dbc_world_safe_locs", "WorldSafeLocs", {56, 88, 88}, world_safe_locs},
    {"dbc_liquid_type", "LiquidType", {16, 16, 180}, liquid_type},
    {"dbc_taxi_nodes", "TaxiNodes", {64, 96, 96}, taxi_nodes},
    {"dbc_taxi_path", "TaxiPath", {16, 16, 16}, taxi_path},
    {"dbc_taxi_path_node", "TaxiPathNode", {36, 44, 44}, taxi_path_node},
    {"dbc_transport_rotation", "TransportRotation", {none, none, 28}, transport_rotation},
    {"dbc_game_object_art_kit", "GameObjectArtKit", {32, 32, 32}, game_object_art_kit},
    {"dbc_destructible_model_data", "DestructibleModelData", {none, none, 76}, destructible_model_data},
    {"dbc_lock_type", "LockType", {116, 212, 212}, lock_type},
    {"dbc_world_state_ui", "WorldStateUI", {156, 252, 252}, world_state_ui},
    {"dbc_dungeon_encounter", "DungeonEncounter", {none, none, 92}, dungeon_encounter},
    {"dbc_lfg_dungeons", "LFGDungeons", {56, 96, 196}, lfg_dungeons},
    {"dbc_lfg_dungeon_expansion", "LFGDungeonExpansion", {none, none, 32}, lfg_dungeon_expansion},
    {"dbc_lfg_dungeon_group", "LFGDungeonGroup", {none, none, 84}, lfg_dungeon_group},
    {"dbc_battlemaster_list", "BattlemasterList", {none, 132, 128}, battlemaster_list},
    {"dbc_pvp_difficulty", "PvpDifficulty", {none, none, 24}, pvp_difficulty},
};

} // namespace

std::span<const TableSpec> world() noexcept
{
    return all;
}

} // namespace cm::extract::db
