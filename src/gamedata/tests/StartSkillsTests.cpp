// SPDX-License-Identifier: MIT
// What a character is born with: the rules, on small tables; and, with the client's own (CM_REAL_CLIENT_DATA), the very spells and skills
// official characters of the first level had in 3.3.5a.
#include "gamedata/StartSkills.h"
#include "gamedata/tests/DataFixture.h"

#include <cm/paths/Paths.h>

#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <cstdlib>
#include <format>
#include <iterator>

using namespace cm::gamedata;
using cm::link::Expansion;

BOOST_AUTO_TEST_SUITE(start_skills_tests)

namespace
{

SkillData skills_of(Expansion version)
{
    SkillData data;
    data.version = version;
    std::vector<SkillLine> lines;
    for (auto const& [id, category] : std::vector<std::pair<std::uint32_t, std::int32_t>>{{95, 6}, {162, 6}, {183, 12}, {777, 7}, {43, 6}, {173, 6}, {98, 10},
             {109, 10}, {26, 7}, {256, 7}, {293, 8}, {413, 8}, {754, 9}, {129, 9}, {762, 9}, {771, 7}, {186, 11}, {118, 6}})
        lines.push_back({.id = id, .category = category, .name = {}});
    data.lines = Table<SkillLine>{std::move(lines)};
    std::vector<SkillRaceClassInfo> rules;
    std::uint32_t id = 0;
    auto const rule = [&](std::uint32_t skill, std::uint32_t races, std::uint32_t classes, std::uint32_t flags, std::uint32_t level = 0, std::uint32_t tier = 0) {
        rules.push_back({.id = ++id, .skill = skill, .race_mask = races, .class_mask = classes, .flags = flags, .min_level = level, .tier = tier, .cost = 0});
    };
    rule(98, 0x4D, 0x5FF, 0x80);
    rule(98, 0xB2, 0x5FF, 0xA0, 0, 21); // to be learned, by the others
    rule(109, 0xB2, 0x5FF, 0x80);
    rule(26, 0, 1, 0x410);
    rule(256, 0, 1, 0x410);
    rule(413, 0, 3, 0x80);
    rule(293, 0, 3, 0x80, 40);
    rule(754, 1, 0x5FF, 0x492);
    rule(129, 0, 0x5FF, 0x80, 0, 63);
    rule(771, 0, 0x5FF, 0);
    rule(186, 0, 0x5FF, 0xA0, 0, 2);
    data.rules = Table<SkillRaceClassInfo>{std::move(rules)};
    return data;
}

SpellData spells_of(Expansion version)
{
    SpellData data;
    data.version = version;
    std::vector<Spell> spells;
    for (auto const id : {78U, 2457U, 284U, 23881U, 45471U, 201U, 668U})
        spells.push_back({.id = id});
    data.client = Table<Spell>{std::move(spells)};
    data.abilities = Table<SkillLineAbility>{{{.id = 1, .skill = 26, .spell = 78, .classes = 1, .skill_needed = 1, .next_rank = 284, .acquired = 2},
        {.id = 2, .skill = 26, .spell = 2457, .classes = 1, .acquired = 2}, {.id = 3, .skill = 26, .spell = 284, .classes = 1},
        {.id = 4, .skill = 256, .spell = 23881, .classes = 1}, {.id = 5, .skill = 256, .spell = 45471, .classes = 1, .acquired = 2},
        {.id = 6, .skill = 43, .spell = 201, .acquired = 2}, {.id = 7, .skill = 98, .spell = 668, .acquired = 2},
        {.id = 8, .skill = 98, .spell = 9999, .acquired = 2}}}; // one the client has not
    data.index();
    return data;
}

std::string text(std::vector<StartSkill> const& skills)
{
    std::string out;
    for (auto const& one : skills)
        out += std::format("{}:{}/{} ", one.skill, one.value, one.most);
    return out;
}

} // namespace

BOOST_AUTO_TEST_CASE(a_human_warrior)
{
    for (auto const version : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
    {
        auto const data = skills_of(version);
        auto const spells = spells_of(version);
        auto const skills = start_skills(data, spells, 1, 1, 1);
        // A class's own skill without a spell yet is not there in 3.3.5a.
        BOOST_TEST(text(skills) == (version == Expansion::wotlk ? "26:5/5 43:1/5 95:1/5 98:300/300 162:1/5 183:5/5 413:1/1 754:5/5 777:1/1 "
                                                                : "26:5/5 43:1/5 95:1/5 98:300/300 162:1/5 183:5/5 256:5/5 413:1/1 754:5/5 "));
        BOOST_TEST((start_spells(spells, skills, 1, 1) == std::vector<std::uint32_t>{78, 201, 668, 2457}));
        // The skill comes with its first spell.
        BOOST_TEST((skill_with(data, spells, 23881, 1, 1, 10) == StartSkill{256, 50, 50}));
        BOOST_TEST(!skill_with(data, spells, 201, 1, 1, 10).has_value());
        BOOST_TEST(!skill_with(data, spells, 23881, 1, 2, 10).has_value());
    }
}

BOOST_AUTO_TEST_CASE(a_death_knight_begins_at_55)
{
    auto const skills = start_skills(skills_of(Expansion::wotlk), spells_of(Expansion::wotlk), 2, 6, 55);
    BOOST_TEST(text(skills) == "43:270/275 95:270/275 109:300/300 118:275/275 129:270/300 162:270/275 183:275/275 762:150/150 771:275/275 777:1/1 ");
}

BOOST_AUTO_TEST_CASE(another_level)
{
    auto const data = skills_of(Expansion::tbc);
    auto const at = [&](StartSkill const& skill, std::uint8_t level) { return at_level(data, skill, 1, 1, level); };
    BOOST_TEST((at({43, 40, 50}, 20) == StartSkill{43, 40, 100}));
    BOOST_TEST((at({43, 40, 50}, 2) == StartSkill{43, 10, 10}));
    BOOST_TEST((at({26, 50, 50}, 20) == StartSkill{26, 100, 100}));
    BOOST_TEST((at({183, 5, 5}, 20) == StartSkill{183, 100, 100}));
    BOOST_TEST((at({754, 5, 5}, 20) == StartSkill{754, 100, 100}));
    BOOST_TEST(!at({98, 300, 300}, 20).has_value());
    BOOST_TEST(!at({413, 1, 1}, 20).has_value());
    BOOST_TEST(!at({186, 75, 75}, 20).has_value());
    BOOST_TEST(!at({9999, 75, 75}, 20).has_value());
}

// Seen in 3.3.5a: their race, their class, their skills, their spells (but 75460, the rogue's: it is in no table of the client).
BOOST_AUTO_TEST_CASE(the_official_ones)
{
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    if (where == nullptr)
    {
        BOOST_TEST_MESSAGE("CM_REAL_CLIENT_DATA is not set: passed over");
        return;
    }
    struct Seen
    {
        std::uint8_t race;
        std::uint8_t class_id;
        std::vector<std::uint32_t> skills;
        std::vector<std::uint32_t> spells;
    };
    std::vector<Seen> const seen{
        {1, 1, {26, 43, 44, 54, 55, 95, 98, 162, 183, 413, 414, 415, 433, 754, 777},
            {78, 81, 107, 196, 198, 201, 202, 203, 204, 522, 668, 2382, 2457, 2479, 3050, 3365, 5301, 6233, 6246, 6247, 6477, 6478, 6603, 7266, 7267, 7355,
                8386, 8737, 9077, 9078, 9116, 9125, 20597, 20598, 20599, 20864, 21651, 21652, 22027, 22810, 32215, 45927, 58985, 59752, 61437, 68398}},
        {6, 7, {54, 95, 109, 115, 124, 136, 162, 183, 374, 375, 414, 415, 433, 777},
            {81, 107, 198, 203, 204, 227, 331, 403, 522, 669, 670, 2382, 2479, 3050, 3365, 6233, 6246, 6247, 6477, 6478, 6603, 7266, 7267, 7355, 8386, 9077,
                9078, 9116, 9125, 20549, 20550, 20551, 20552, 21651, 21652, 22027, 22810, 27763, 45927, 61437, 68398, 75461}},
        {8, 3, {44, 45, 51, 95, 109, 162, 163, 172, 183, 315, 414, 415, 733, 777},
            {75, 81, 196, 197, 203, 204, 264, 522, 669, 2382, 2479, 2973, 3050, 3365, 6233, 6246, 6247, 6477, 6478, 6603, 7266, 7267, 7341, 7355, 8386, 9077,
                9078, 9125, 13358, 20555, 20557, 20558, 21651, 21652, 22027, 22810, 24949, 26290, 26297, 34082, 45927, 58943, 61437, 68398}},
        {3, 3, {44, 46, 51, 95, 98, 101, 111, 162, 163, 172, 183, 414, 415, 777},
            {75, 81, 196, 197, 203, 204, 266, 522, 668, 672, 2382, 2479, 2481, 2973, 3050, 3365, 6233, 6246, 6247, 6477, 6478, 6603, 7266, 7267, 7355, 8386,
                9077, 9078, 9125, 13358, 20594, 20595, 20596, 21651, 21652, 22027, 22810, 24949, 34082, 45927, 59224, 61437, 68398}},
        {1, 4, {38, 95, 98, 118, 162, 173, 176, 183, 253, 414, 415, 754, 777},
            {81, 203, 204, 522, 668, 674, 1180, 1752, 2098, 2382, 2479, 2567, 2764, 3050, 3365, 6233, 6246, 6247, 6477, 6478, 6603, 7266, 7267, 7355, 8386,
                9077, 9078, 9125, 16092, 20597, 20598, 20599, 20864, 21184, 21651, 21652, 22027, 22810, 45927, 58985, 59752, 61437, 68398}},
    };
    auto client = ClientData::open(cm::paths::from_utf8(where), Expansion::wotlk);
    BOOST_TEST_REQUIRE(client.has_value(), (client ? "" : client.error()));
    auto const data = SkillData::read(*client).value();
    auto const spells = SpellData::read(*client).value();
    for (auto const& one : seen)
    {
        auto const skills = start_skills(data, spells, one.race, one.class_id, 1);
        std::vector<std::uint32_t> numbers;
        for (auto const& skill : skills)
            numbers.push_back(skill.skill);
        BOOST_TEST((numbers == one.skills));
        auto const given = start_spells(spells, skills, one.race, one.class_id);
        std::vector<std::uint32_t> other;
        std::ranges::set_symmetric_difference(given, one.spells, std::back_inserter(other));
        BOOST_TEST(other.empty(), std::format("race {}, class {}: {}", one.race, one.class_id, other.empty() ? 0 : other.front()));
    }
}

BOOST_AUTO_TEST_SUITE_END()
