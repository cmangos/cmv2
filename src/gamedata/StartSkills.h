// SPDX-License-Identifier: MIT
// The skills a character is born with, and the spells they give. The client has nearly all of it: its class's own skills, the armours it may wear
// from the first level, what its race knows and speaks (SkillRaceClassInfo), and the spells of a skill (SkillLineAbility). It does not say
// which weapons a race and a class begin with: the short list of StartSkills.cpp does.
//
// Compared to some 1 700 official characters from 2.3 to 3.3.5a: all have the skills found here; those of the first level seen in 3.3.5a
// know the very spells found here, no more and no less.
#pragma once

#include "gamedata/Characters.h"
#include "gamedata/ClientData.h"
#include "gamedata/SpellTables.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace cm::gamedata
{

struct StartSkill
{
    std::uint32_t skill = 0;
    std::uint32_t value = 0;
    std::uint32_t most = 0;

    friend bool operator==(StartSkill const&, StartSkill const&) = default;
};

struct SkillData
{
    link::Expansion version = link::Expansion::classic;
    Table<SkillLine> lines;
    Table<SkillRaceClassInfo> rules;

    [[nodiscard]] static cm::expected<SkillData, std::string> read(ClientData& client);
    [[nodiscard]] bool is_profession(std::uint32_t skill) const noexcept; // one of the two a character may have
};

// By their numbers. `level`: where it begins, 55 for a death knight. In 3.3.5a a class's own skill comes with its first spell, not before.
[[nodiscard]] std::vector<StartSkill> start_skills(
    SkillData const& data, SpellData const& spells, std::uint8_t race, std::uint8_t class_id, std::uint8_t level);
// Those these skills give it at once, by their numbers.
[[nodiscard]] std::vector<std::uint32_t> start_spells(
    SpellData const& data, std::vector<StartSkill> const& skills, std::uint8_t race, std::uint8_t class_id);
// The skill of its class this spell belongs to, as it is at this level: it comes with the spell. Nothing: it is of none.
[[nodiscard]] std::optional<StartSkill> skill_with(
    SkillData const& data, SpellData const& spells, std::uint32_t spell, std::uint8_t race, std::uint8_t class_id, std::uint8_t level);
// What a skill it has becomes at another level: nothing when the level says nothing of it (a language, an armour, a profession).
[[nodiscard]] std::optional<StartSkill> at_level(
    SkillData const& data, StartSkill const& skill, std::uint8_t race, std::uint8_t class_id, std::uint8_t level);

} // namespace cm::gamedata
