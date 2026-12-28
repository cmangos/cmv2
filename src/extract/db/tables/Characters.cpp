// SPDX-License-Identifier: MIT
// The characters: races, classes, skills, what they say.
#include "extract/db/tables/Fields.h"

namespace cm::extract::db
{

using namespace fields;

namespace
{

constexpr Field chr_races[] = {
    u32("Flags", 1), // 1: not a player's
    u32("FactionID", 2), // of FactionTemplate
    u32("MaleDisplayID", 4),
    u32("FemaleDisplayID", 5),
    string("ClientPrefix", 6), // of its files: "Hu"
    u32("BaseLanguage", 8, 8, 7),
    u32("StartingTaxiNodes", 14, none, none), // those it knows from the start: 1 << (TaxiNodes - 1)
    string("ClientFileString", 15, 12, 11), // "Human"
    u32("CinematicSequenceID", 16, 13, 12),
    text("Name_lang", 17, 14, 14),
    text("Name_female_lang", none, 31, 31),
    text("Name_male_lang", none, 48, 48),
    u32("Required_expansion", none, 68, 68),
};

constexpr Field chr_classes[] = {
    u32("DamageBonusStat", 2, 1, 1),
    u32("DisplayPower", 3, 2, 2),
    string("PetNameToken", 4, 3, 3), // "PET", "DEMON"
    text("Name_lang", 5, 4, 4),
    text("Name_female_lang", none, 21, 21),
    text("Name_male_lang", none, 38, 38),
    string("Filename", 14, 55, 55), // "WARRIOR"
    u32("SpellClassSet", 15, 56, 56),
    u32("Flags", 16, 57, 57), // in 1.12.1, only whether it has a relic slot (0 or 1): 8 among the flags after
    u32("CinematicSequenceID", none, none, 58),
    u32("Required_expansion", none, none, 59),
};

constexpr Field char_start_outfit[] = {
    byte("RaceID", 4),
    byte("ClassID", 5),
    byte("SexID", 6),
    byte("OutfitID", 7),
    i32("ItemID", 2).times(12, 12, 24), // 0 or -1: none
    i32("DisplayItemID", 14, 14, 26).times(12, 12, 24),
    i32("InventoryType", 26, 26, 50).times(12, 12, 24),
};

constexpr Field skill_line[] = {
    i32("CategoryID", 1),
    u32("SkillCostsID", 2),
    text("DisplayName_lang", 3),
    text("Description_lang", 12, 20, 20),
    u32("SpellIconID", 21, 37, 37),
    text("AlternateVerb_lang", none, none, 38), // on the button that makes: "Enchant"
    u32("CanLink", none, none, 55),
};

constexpr Field skill_line_ability[] = {
    u32("SkillLine", 1),
    u32("Spell", 2),
    u32("RaceMask", 3), // 0: all
    u32("ClassMask", 4),
    u32("MinSkillLineRank", 7),
    u32("SupercededBySpell", 8), // the next rank, which takes its place
    u32("AcquireMethod", 9), // 1: at the rank it needs; 2: with the skill
    u32("TrivialSkillLineRankHigh", 10), // where a recipe turns grey, then green
    u32("TrivialSkillLineRankLow", 11),
    u32("CharacterPoints", 13, 13, 12).times(2), // the second: what a hunter's pet pays to learn it
};

constexpr Field emotes[] = {
    string("EmoteSlashCommand", 1),
    u32("AnimID", 2),
    u32("EmoteFlags", 3),
    u32("EmoteSpecProc", 4), // 0: once; 1: a stand state; 2: until another
    u32("EmoteSpecProcParam", 5), // the stand state
    i32("EventSoundID", 6),
};

constexpr Field emotes_text[] = {string("Name", 1), u32("EmoteID", 2), u32("EmoteText", 3).times(16)};

constexpr Field chat_channels[] = {
    u32("Flags", 1),
    u32("FactionGroup", 2),
    text("Name_lang", 3), // "General - %s": with the zone
    text("Shortcut_lang", 12, 20, 20), // "General"
};

constexpr Field char_base_info[] = {byte("RaceID", 0), byte("ClassID", 1)}; // the pairs that can be made
// The looks there are: what a character asks for must be one of them.
constexpr Field char_sections[] = {
    u32("RaceID", 1),
    u32("SexID", 2),
    u32("BaseSection", 3), // 0: skin, 1: face, 2: facial hair, 3: hair, 4: underwear
    u32("VariationIndex", 4, 4, 8),
    u32("ColorIndex", 5, 5, 9),
    u32("Flags", 9, 9, 7), // 1: not a player's; in 3.3.5a, 1: a player's, 4: a death knight's, 8: not a player's
};
constexpr Field character_facial_hair_styles[] = {u32("RaceID", 0), u32("SexID", 1), u32("VariationID", 2)};
constexpr Field barber_shop_style[] = {
    u32("Type", 1), // 0: hair, 2: facial hair, 3: skin
    text("DisplayName_lang", 2),
    text("Description_lang", 19),
    real("Cost_Modifier", 36),
    u32("Race", 37),
    u32("Sex", 38),
    u32("Data", 39), // the look, as in CharSections
};
constexpr Field char_titles[] = {
    u32("Condition_ID", 1),
    text("Name_lang", 2), // "Private %s"
    text("Name1_lang", 19), // a woman's
    u32("Mask_ID", 36), // its bit among those a character has
};
constexpr Field skill_line_category[] = {text("Name_lang", 1), u32("SortIndex", 10, 18, 18)};
constexpr Field skill_race_class_info[] = {
    u32("SkillID", 1),
    u32("RaceMask", 2),
    u32("ClassMask", 3),
    u32("Flags", 4),
    u32("MinLevel", 5),
    u32("SkillTierID", 6), // of SkillTiers
    u32("SkillCostIndex", 7), // which cost of SkillCostsData
};
constexpr Field skill_tiers[] = {u32("Cost", 1).times(16), u32("Value", 17).times(16)}; // the highest rank at each tier
constexpr Field skill_costs_data[] = {u32("SkillCostsID", 1), u32("Cost", 2).times(3)};
constexpr Field talent[] = {
    u32("TabID", 1),
    u32("TierID", 2),
    u32("ColumnIndex", 3),
    u32("SpellRank", 4).times(9),
    u32("PrereqTalent", 13).times(3),
    u32("PrereqRank", 16).times(3), // from 0
    u32("Flags", 19),
    u32("RequiredSpellID", 20),
    u32("CategoryMask", none, none, 21).times(2), // the pets that may: 1 << CategoryEnumID of CreatureFamily
};
constexpr Field talent_tab[] = {
    text("Name_lang", 1),
    u32("SpellIconID", 10, 18, 18),
    u32("RaceMask", 11, 19, 19),
    u32("ClassMask", 12, 20, 20),
    u32("CategoryEnumID", none, none, 21), // of a pet: 1 << PetTalentType of CreatureFamily
    u32("OrderIndex", 13, 21, 22),
    string("BackgroundFile", 14, 22, 23), // "ShamanElementalCombat"
};
constexpr Field glyph_properties[] = {u32("SpellID", 1), u32("GlyphSlotFlags", 2), u32("SpellIconID", 3)};
constexpr Field glyph_slot[] = {u32("Type", 1), u32("Tooltip", 2)};
constexpr Field emotes_text_data[] = {text("Text_lang", 1)};
constexpr Field emotes_text_sound[] = {u32("EmotesTextID", 1), u32("RaceID", 2), u32("SexID", 3), u32("SoundID", 4)};
constexpr Field languages[] = {text("Name_lang", 1)};
// What a name may not hold: regular expressions, where \\< and \\> are the ends of a word.
constexpr Field names_refused[] = {string("Name", 1), i32("Language", none, 2, 2)}; // -1: all
constexpr Field cinematic_sequences[] = {u32("Camera", 2).times(8)};
constexpr Field cinematic_camera[] = {string("Model", 1), real("Origin", 3).times(3), real("OriginFacing", 6)};
constexpr Field movie[] = {string("Filename", 1), u32("Volume", 2)};

constexpr TableSpec all[] = {
    {"dbc_chr_races", "ChrRaces", {116, 276, 276}, chr_races},
    {"dbc_chr_classes", "ChrClasses", {68, 232, 240}, chr_classes},
    {"dbc_char_start_outfit", "CharStartOutfit", {152, 152, 296}, char_start_outfit, 4},
    {"dbc_skill_line", "SkillLine", {88, 152, 224}, skill_line},
    {"dbc_skill_line_ability", "SkillLineAbility", {60, 60, 56}, skill_line_ability},
    {"dbc_emotes", "Emotes", {28, 28, 28}, emotes},
    {"dbc_emotes_text", "EmotesText", {76, 76, 76}, emotes_text},
    {"dbc_chat_channels", "ChatChannels", {84, 148, 148}, chat_channels},
    {"dbc_char_base_info", "CharBaseInfo", {2, 2, 2}, char_base_info, 2, Ids::row_number},
    {"dbc_char_sections", "CharSections", {40, 40, 40}, char_sections},
    {"dbc_character_facial_hair_styles", "CharacterFacialHairStyles", {36, 44, 32}, character_facial_hair_styles, 0, Ids::row_number},
    {"dbc_barber_shop_style", "BarberShopStyle", {none, none, 160}, barber_shop_style},
    {"dbc_char_titles", "CharTitles", {none, 148, 148}, char_titles},
    {"dbc_skill_line_category", "SkillLineCategory", {44, 76, 76}, skill_line_category},
    {"dbc_skill_race_class_info", "SkillRaceClassInfo", {32, 32, 32}, skill_race_class_info},
    {"dbc_skill_tiers", "SkillTiers", {132, 132, 132}, skill_tiers},
    {"dbc_skill_costs_data", "SkillCostsData", {20, 20, 20}, skill_costs_data},
    {"dbc_talent", "Talent", {84, 84, 92}, talent},
    {"dbc_talent_tab", "TalentTab", {60, 92, 96}, talent_tab},
    {"dbc_glyph_properties", "GlyphProperties", {none, none, 16}, glyph_properties},
    {"dbc_glyph_slot", "GlyphSlot", {none, none, 12}, glyph_slot},
    {"dbc_emotes_text_data", "EmotesTextData", {40, 72, 72}, emotes_text_data},
    {"dbc_emotes_text_sound", "EmotesTextSound", {20, 20, 20}, emotes_text_sound},
    {"dbc_languages", "Languages", {40, 72, 72}, languages},
    {"dbc_names_profanity", "NamesProfanity", {8, 12, 12}, names_refused},
    {"dbc_names_reserved", "NamesReserved", {8, 12, 12}, names_refused},
    {"dbc_cinematic_sequences", "CinematicSequences", {40, 40, 40}, cinematic_sequences},
    {"dbc_cinematic_camera", "CinematicCamera", {28, 28, 28}, cinematic_camera},
    {"dbc_movie", "Movie", {none, none, 12}, movie},
};

} // namespace

std::span<const TableSpec> characters() noexcept
{
    return all;
}

} // namespace cm::extract::db
