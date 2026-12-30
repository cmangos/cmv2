// SPDX-License-Identifier: MIT
#include "gamedata/StartSkills.h"

#include <algorithm>
#include <array>
#include <bit>
#include <initializer_list>
#include <utility>

namespace cm::gamedata
{

namespace
{

using link::Expansion;

// SkillLine::category
constexpr std::int32_t weapons = 6;
constexpr std::int32_t of_class = 7;
constexpr std::int32_t armours = 8;
constexpr std::int32_t secondary = 9; // the races' own too
constexpr std::int32_t languages = 10;
constexpr std::int32_t professions = 11;

constexpr std::uint32_t class_line = 0x400; // of SkillRaceClassInfo::flags
constexpr std::uint32_t dual_wield = 118;
constexpr std::uint32_t defense = 95;
constexpr std::uint32_t frost_of_death_knights = 771; // its row in the client is every class's
constexpr std::array of_all{defense, 162U, 183U};     // unarmed; what every character does: open, attack
constexpr std::uint32_t mounts = 777;                 // 3.3.5a: those it collected
constexpr std::uint8_t death_knight = 6;

constexpr std::uint32_t of(std::initializer_list<unsigned> numbers) // of a race or a class, a bit each
{
    std::uint32_t out = 0;
    for (auto const number : numbers)
        out |= 1U << (number - 1);
    return out;
}

constexpr std::uint32_t human = of({1});
constexpr std::uint32_t orc = of({2});
constexpr std::uint32_t dwarf = of({3});
constexpr std::uint32_t night_elf = of({4});
constexpr std::uint32_t undead = of({5});
constexpr std::uint32_t tauren = of({6});
constexpr std::uint32_t gnome = of({7});
constexpr std::uint32_t troll = of({8});
constexpr std::uint32_t blood_elf = of({10});
constexpr std::uint32_t draenei = of({11});

constexpr std::uint32_t warrior = of({1});
constexpr std::uint32_t paladin = of({2});
constexpr std::uint32_t hunter = of({3});
constexpr std::uint32_t rogue = of({4});
constexpr std::uint32_t priest = of({5});
constexpr std::uint32_t knight = of({6});
constexpr std::uint32_t shaman = of({7});
constexpr std::uint32_t mage = of({8});
constexpr std::uint32_t warlock = of({9});
constexpr std::uint32_t druid = of({11});
constexpr std::uint32_t any = 0;

struct Trained // with its race and its class
{
    std::uint32_t skill = 0;
    std::uint32_t classes = 0;
    std::uint32_t races = any;
    Expansion since = Expansion::classic;
};
constexpr std::array trained{
    // swords, of one hand then two
    Trained{43, warrior, human | orc | night_elf | undead | gnome | draenei},
    Trained{43, paladin, blood_elf},
    Trained{43, hunter, draenei},
    Trained{43, knight},
    Trained{55, warrior, undead | draenei},
    Trained{55, warrior, human, Expansion::wotlk},
    Trained{55, paladin, blood_elf},
    Trained{55, knight},
    // axes
    Trained{44, warrior, human | orc | dwarf | tauren | troll},
    Trained{44, hunter, orc | dwarf | tauren | troll},
    Trained{44, knight},
    Trained{172, warrior, orc | dwarf},
    Trained{172, hunter, orc | dwarf | tauren | troll, Expansion::wotlk},
    Trained{172, knight},
    // maces
    Trained{54, warrior, human | dwarf | night_elf | tauren | gnome | draenei},
    Trained{54, paladin, human | dwarf | draenei},
    Trained{54, priest | shaman},
    Trained{54, druid, tauren},
    Trained{160, warrior, tauren},
    Trained{160, paladin, human | dwarf | draenei},
    // daggers, thrown weapons
    Trained{173, warrior, night_elf | undead | gnome | troll},
    Trained{173, hunter, night_elf | blood_elf},
    Trained{173, rogue | warlock},
    Trained{173, druid, night_elf},
    Trained{176, warrior, troll},
    Trained{176, rogue},
    // bows, guns, crossbows
    Trained{45, hunter, orc | night_elf | troll | blood_elf},
    Trained{46, hunter, dwarf | tauren},
    Trained{226, hunter, draenei},
    // staves, wands, polearms
    Trained{136, shaman | mage | druid},
    Trained{228, priest | mage | warlock},
    Trained{229, knight},
    // two weapons at once; first aid and riding
    Trained{dual_wield, knight},
    Trained{dual_wield, rogue, any, Expansion::wotlk},
    Trained{129, knight},
    Trained{762, knight},
};
constexpr std::uint32_t first_aid = 129;
constexpr std::uint32_t riding = 762;

// Given by a skill in the client's tables, and that no official character of its first level had: a second set of talents, what
// a talent gives.
constexpr std::array never_given{18822U, 45471U, 56816U, 60348U, 63644U, 63645U, 75445U};

constexpr bool is_for(std::uint32_t mask, std::uint8_t number) noexcept
{
    return mask == 0 || (number != 0 && number <= 32 && (mask >> (number - 1U) & 1U) != 0);
}

std::uint32_t every_race(Expansion version) noexcept // that is played
{
    return version >= Expansion::tbc ? 0x6FFU : 0xFFU;
}

// A line of the client's tables says that they are born with it.
bool born_with(SkillRaceClassInfo const& rule, std::int32_t category, Expansion version) noexcept
{
    auto const races = every_race(version);
    switch (category)
    {
    case languages: return rule.tier == 0 && rule.race_mask != 0 && (rule.race_mask & races) != races; // else one to be learned
    case of_class: return std::has_single_bit(rule.class_mask) && (rule.flags & class_line) != 0;
    case armours: return rule.min_level < 2;
    case secondary: return rule.tier == 0 && std::has_single_bit(rule.race_mask) && rule.flags != 0;
    default: return false;
    }
}

// Whom the tables give one more of: what a class's own skill is worth is its level's, five a level, always.
StartSkill valued(std::uint32_t skill, std::int32_t category, std::uint8_t level) noexcept
{
    std::uint32_t const full = 5U * level;
    if (category == languages)
        return {skill, 300, 300};
    if (category == armours || skill == mounts)
        return {skill, 1, 1};
    if (skill == first_aid)
        return {skill, 270, 300};
    if (skill == riding)
        return {skill, 150, 150};
    if (category == weapons && skill != dual_wield) // to be raised by using them
        return {skill, level > 1 ? 5U * (level - 1U) : 1U, full};
    return {skill, full, full};
}

} // namespace

cm::expected<SkillData, std::string> SkillData::read(ClientData& client)
{
    SkillData out;
    out.version = client.version();
    auto lines = client.read<SkillLine>();
    if (!lines)
        return cm::unexpected(lines.error());
    auto rules = client.read<SkillRaceClassInfo>();
    if (!rules)
        return cm::unexpected(rules.error());
    out.lines = std::move(*lines);
    out.rules = std::move(*rules);
    return out;
}

bool SkillData::is_profession(std::uint32_t skill) const noexcept
{
    auto const* const line = lines.find(skill);
    return line != nullptr && line->category == professions;
}

std::vector<StartSkill> start_skills(
    SkillData const& data, SpellData const& spells, std::uint8_t race, std::uint8_t class_id, std::uint8_t level)
{
    std::vector<std::uint32_t> found{of_all.begin(), of_all.end()};
    if (data.version >= Expansion::wotlk)
        found.push_back(mounts);
    for (auto const& rule : data.rules.rows())
    {
        auto const* const line = data.lines.find(rule.skill);
        if (line == nullptr || !is_for(rule.race_mask, race) || !is_for(rule.class_mask, class_id) || !born_with(rule, line->category, data.version))
            continue;
        if (line->category == of_class && data.version >= Expansion::wotlk &&
            start_spells(spells, {valued(rule.skill, line->category, level)}, race, class_id).empty())
            continue;
        found.push_back(rule.skill);
    }
    if (class_id == death_knight)
        found.push_back(frost_of_death_knights);
    for (auto const& one : trained)
        if (data.version >= one.since && is_for(one.races, race) && is_for(one.classes, class_id))
            found.push_back(one.skill);
    std::ranges::sort(found);
    auto const again = std::ranges::unique(found);
    found.erase(again.begin(), again.end());
    std::vector<StartSkill> out;
    for (auto const skill : found)
        if (auto const* const line = data.lines.find(skill))
            out.push_back(valued(skill, line->category, level));
    return out;
}

std::vector<std::uint32_t> start_spells(
    SpellData const& data, std::vector<StartSkill> const& skills, std::uint8_t race, std::uint8_t class_id)
{
    std::vector<std::uint32_t> out;
    for (auto const& row : data.abilities.rows())
    {
        auto const skill = std::ranges::find(skills, row.skill, &StartSkill::skill);
        if (skill == skills.end() || !is_for(row.races, race) || !is_for(row.classes, class_id) || data.find(row.spell) == nullptr)
            continue;
        bool const given = row.acquired == 2 || (row.acquired == 1 && row.skill_needed <= skill->value);
        if (given && std::ranges::find(never_given, row.spell) == never_given.end())
            out.push_back(row.spell);
    }
    std::ranges::sort(out);
    auto const again = std::ranges::unique(out);
    out.erase(again.begin(), again.end());
    return out;
}

std::optional<StartSkill> skill_with(
    SkillData const& data, SpellData const& spells, std::uint32_t spell, std::uint8_t race, std::uint8_t class_id, std::uint8_t level)
{
    for (auto const* const row : spells.abilities_of(spell))
        if (auto const* const line = data.lines.find(row->skill); line != nullptr && line->category == of_class && is_for(row->races, race) &&
                                                                 is_for(row->classes, class_id))
            for (auto const& rule : data.rules.rows())
                if (rule.skill == row->skill && is_for(rule.race_mask, race) && is_for(rule.class_mask, class_id) &&
                    (born_with(rule, line->category, data.version) || (rule.skill == frost_of_death_knights && class_id == death_knight)))
                    return valued(rule.skill, line->category, level);
    return std::nullopt;
}

std::optional<StartSkill> at_level(
    SkillData const& data, StartSkill const& skill, std::uint8_t race, std::uint8_t class_id, std::uint8_t level)
{
    auto const* const line = data.lines.find(skill.skill);
    if (line == nullptr || line->category == languages || line->category == armours || skill.skill == first_aid || skill.skill == riding || skill.skill == mounts)
        return std::nullopt;
    std::uint32_t const full = 5U * level;
    if (line->category == weapons && skill.skill != dual_wield)
        return StartSkill{skill.skill, std::min(skill.value, full), full};
    if (std::ranges::contains(of_all, skill.skill))
        return StartSkill{skill.skill, full, full};
    for (auto const& rule : data.rules.rows())
        if (rule.skill == skill.skill && is_for(rule.race_mask, race) && is_for(rule.class_mask, class_id) &&
            (skill.skill == dual_wield || skill.skill == frost_of_death_knights || born_with(rule, line->category, data.version)))
            return StartSkill{skill.skill, full, full};
    return std::nullopt;
}

} // namespace cm::gamedata
