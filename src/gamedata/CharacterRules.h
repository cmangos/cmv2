// SPDX-License-Identifier: MIT
// What the client's tables allow of a new character: its race with its class, its looks, what it wears, its skills.
// Questions to tables in memory, with no network and no database: any thread may ask.
//
// What the client does not know, and the world database will say: where a character begins, how many of each thing it has,
// its first spells, its action bars, its values at level 1. And what is a server's choice: a death knight for who has a
// character of level 55, one side only on a PvP realm, how many characters.
#pragma once

#include "gamedata/Characters.h"
#include "gamedata/ClientData.h"

#include <cstdint>
#include <string>
#include <vector>

namespace cm::gamedata
{

struct CharacterData
{
    link::Expansion version = link::Expansion::classic;
    Table<ChrRace> races;
    Table<ChrClass> classes;
    Table<CharBaseInfo> combinations;
    Table<CharStartOutfit> outfits;
    Table<CharSection> sections;
    Table<CharacterFacialHairStyle> facial_hairs;
    Table<SkillLine> skills;
    Table<SkillRaceClassInfo> skill_rules;

    [[nodiscard]] static cm::expected<CharacterData, std::string> read(ClientData& client);
};

// As the client sends it (CMSG_CHAR_CREATE).
struct Appearance
{
    std::uint8_t skin = 0;
    std::uint8_t face = 0;
    std::uint8_t hair_style = 0;
    std::uint8_t hair_color = 0;
    std::uint8_t facial_hair = 0;
};

// A player may be of this race and this class in this version of the game.
[[nodiscard]] bool go_together(CharacterData const& data, std::uint8_t race, std::uint8_t class_id);

// The expansion the account needs for them: 0 none, 1 The Burning Crusade, 2 Wrath of the Lich King.
[[nodiscard]] std::uint32_t expansion_needed(CharacterData const& data, std::uint8_t race, std::uint8_t class_id);

// The character screen offers these looks: neither those of the creatures only, nor the hairstyles only a barber makes, and
// the death knights' to them alone. The race and the class are not looked at together.
[[nodiscard]] bool looks_allowed(CharacterData const& data, std::uint8_t race, std::uint8_t class_id, std::uint8_t sex,
                                 Appearance const& looks);

struct StartItem
{
    std::uint32_t item = 0;
    std::uint32_t display = 0;       // 0: none
    std::uint8_t inventory_type = 0; // where it is worn; 0: nowhere

    friend bool operator==(StartItem const&, StartItem const&) = default;
};

// What it has at first, in the client's order; nothing when the client has no row for them.
[[nodiscard]] std::vector<StartItem> start_items(CharacterData const& data, std::uint8_t race, std::uint8_t class_id, std::uint8_t sex);
[[nodiscard]] std::vector<StartItem> start_items(Table<CharStartOutfit> const& outfits, std::uint8_t race, std::uint8_t class_id, std::uint8_t sex);

// The rule a skill follows for them, or null: they cannot have it.
[[nodiscard]] SkillRaceClassInfo const* skill_rule(CharacterData const& data, std::uint8_t race, std::uint8_t class_id,
                                                   std::uint32_t skill);
// All the skills they can have some day, one rule for each. Which ones they have at level 1 is not in the client.
[[nodiscard]] std::vector<SkillRaceClassInfo const*> skills_open_to(CharacterData const& data, std::uint8_t race,
                                                                    std::uint8_t class_id);

} // namespace cm::gamedata
