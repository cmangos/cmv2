// SPDX-License-Identifier: MIT
// The client's tables that say how a character is made: races, classes, looks, what they wear, their skills.
// Which of them go together, and which a player may ask for: CharacterRules.h.
#pragma once

#include "gamedata/Description.h"

#include <array>
#include <cstdint>
#include <string_view>

namespace cm::gamedata
{

struct ChrRace
{
    static constexpr std::uint32_t not_a_players = 1; // of flags

    std::uint32_t id = 0;
    std::uint32_t flags = 0;
    std::uint32_t faction = 0; // of FactionTemplate
    std::uint32_t male_display = 0;
    std::uint32_t female_display = 0;
    std::uint32_t base_language = 0;        // 1: Orcish, the Horde's; 7: Common, the Alliance's
    std::uint32_t starting_taxi_nodes = 0;  // 1.12.1 only: 1 << (TaxiNodes - 1)
    std::uint32_t cinematic = 0;            // of CinematicSequences
    std::uint32_t required_expansion = 0;   // of the account: 0 none, 1 The Burning Crusade
    std::string_view name{};

    static constexpr auto table()
    {
        return describe("dbc_chr_races", column<&ChrRace::flags>("Flags"), column<&ChrRace::faction>("FactionID"),
                        column<&ChrRace::male_display>("MaleDisplayID"), column<&ChrRace::female_display>("FemaleDisplayID"),
                        column<&ChrRace::base_language>("BaseLanguage"),
                        column<&ChrRace::starting_taxi_nodes>("StartingTaxiNodes").nullable(),
                        column<&ChrRace::cinematic>("CinematicSequenceID"),
                        column<&ChrRace::required_expansion>("Required_expansion").nullable(), column<&ChrRace::name>("Name_lang"));
    }
};

struct ChrClass
{
    std::uint32_t id = 0;
    std::uint32_t display_power = 0; // 0 mana, 1 rage, 3 energy, 6 runic power
    std::uint32_t spell_class_set = 0;
    std::uint32_t flags = 0;
    std::uint32_t cinematic = 0; // instead of its race's; 0: none of its own
    std::uint32_t required_expansion = 0;
    std::string_view name{};

    static constexpr auto table()
    {
        return describe("dbc_chr_classes", column<&ChrClass::display_power>("DisplayPower"),
                        column<&ChrClass::spell_class_set>("SpellClassSet"), column<&ChrClass::flags>("Flags"),
                        column<&ChrClass::cinematic>("CinematicSequenceID").nullable(),
                        column<&ChrClass::required_expansion>("Required_expansion").nullable(), column<&ChrClass::name>("Name_lang"));
    }
};

// A class a race may have.
struct CharBaseInfo
{
    std::uint32_t id = 0; // its place in the client's file
    std::uint8_t race = 0;
    std::uint8_t class_id = 0;

    static constexpr auto table()
    {
        return describe("dbc_char_base_info", column<&CharBaseInfo::race>("RaceID"), column<&CharBaseInfo::class_id>("ClassID"));
    }
};

// What a new character has. How many of each (food, water) is not in the client.
struct CharStartOutfit
{
    std::uint32_t id = 0;
    std::uint8_t race = 0;
    std::uint8_t class_id = 0;
    std::uint8_t sex = 0;
    std::uint8_t outfit = 0;               // 0 in every row
    std::array<std::int32_t, 24> items{};  // 0 or -1: none
    std::array<std::int32_t, 24> displays{}; // of ItemDisplayInfo
    std::array<std::int32_t, 24> inventory_types{};

    static constexpr auto table()
    {
        return describe("dbc_char_start_outfit", column<&CharStartOutfit::race>("RaceID"),
                        column<&CharStartOutfit::class_id>("ClassID"), column<&CharStartOutfit::sex>("SexID"),
                        column<&CharStartOutfit::outfit>("OutfitID"),
                        column<&CharStartOutfit::items>("ItemID").nullable(), // 12 before 3.3.5a
                        column<&CharStartOutfit::displays>("DisplayItemID").nullable(),
                        column<&CharStartOutfit::inventory_types>("InventoryType").nullable());
    }
};

// A look of a part of the body, in one colour.
struct CharSection
{
    enum class Part : std::uint8_t
    {
        skin = 0,        // variation: 0; colour: the skin's
        face = 1,        // variation: the face; colour: the skin's
        facial_hair = 2, // variation: the facial hair; colour: the hair's
        hair = 3,        // variation: the style; colour: the hair's
        underwear = 4,
    };

    std::uint32_t id = 0;
    std::uint8_t race = 0;
    std::uint8_t sex = 0;
    Part part = Part::skin;
    std::uint8_t variation = 0;
    std::uint8_t color = 0;
    std::uint8_t flags = 0; // whose it is, and 3.3.5a does not say it as the others do: CharacterRules.cpp

    static constexpr auto table()
    {
        return describe("dbc_char_sections", column<&CharSection::race>("RaceID"), column<&CharSection::sex>("SexID"),
                        column<&CharSection::part>("BaseSection"), column<&CharSection::variation>("VariationIndex"),
                        column<&CharSection::color>("ColorIndex"), column<&CharSection::flags>("Flags"));
    }
};

// A beard, a moustache, earrings, tusks, markings: what a race and a sex have in the place of facial hair.
struct CharacterFacialHairStyle
{
    std::uint32_t id = 0; // its place in the client's file
    std::uint8_t race = 0;
    std::uint8_t sex = 0;
    std::uint8_t variation = 0;

    static constexpr auto table()
    {
        return describe("dbc_character_facial_hair_styles", column<&CharacterFacialHairStyle::race>("RaceID"),
                        column<&CharacterFacialHairStyle::sex>("SexID"),
                        column<&CharacterFacialHairStyle::variation>("VariationID"));
    }
};

struct SkillLine
{
    std::uint32_t id = 0;
    std::int32_t category = 0; // of SkillLineCategory: 6 weapons, 7 class, 8 armour, 9 secondary, 10 languages, 11 professions
    std::string_view name{};

    static constexpr auto table()
    {
        return describe("dbc_skill_line", column<&SkillLine::category>("CategoryID"), column<&SkillLine::name>("DisplayName_lang"));
    }
};

// A skill, for some races and classes, with the rules it follows for them.
struct SkillRaceClassInfo
{
    std::uint32_t id = 0;
    std::uint32_t skill = 0;
    std::uint32_t race_mask = 0; // 1 << (race - 1); 0: all
    std::uint32_t class_mask = 0;
    std::uint32_t flags = 0;
    std::uint32_t min_level = 0;
    std::uint32_t tier = 0; // of SkillTiers
    std::uint32_t cost = 0; // of SkillCostsData

    static constexpr auto table()
    {
        return describe("dbc_skill_race_class_info", column<&SkillRaceClassInfo::skill>("SkillID"),
                        column<&SkillRaceClassInfo::race_mask>("RaceMask"), column<&SkillRaceClassInfo::class_mask>("ClassMask"),
                        column<&SkillRaceClassInfo::flags>("Flags"), column<&SkillRaceClassInfo::min_level>("MinLevel"),
                        column<&SkillRaceClassInfo::tier>("SkillTierID"), column<&SkillRaceClassInfo::cost>("SkillCostIndex"));
    }
};

} // namespace cm::gamedata
