// SPDX-License-Identifier: MIT
// On tables made here, with no database.
#include "gamedata/CharacterRules.h"

#include <boost/test/unit_test.hpp>

#include <vector>

using namespace cm::gamedata;
using cm::link::Expansion;
using Part = CharSection::Part;

namespace
{

constexpr std::uint8_t human = 1;
constexpr std::uint8_t dwarf = 3;
constexpr std::uint8_t goblin = 9;
constexpr std::uint8_t warrior = 1;
constexpr std::uint8_t death_knight = 6;
constexpr std::uint8_t mage = 8;
constexpr std::uint8_t male = 0;
constexpr std::uint8_t female = 1;

constexpr auto versions = {Expansion::classic, Expansion::tbc, Expansion::wotlk};

CharacterData some(Expansion version)
{
    CharacterData out;
    out.version = version;
    out.races = Table<ChrRace>{
        {{.id = human, .flags = 12}, {.id = dwarf, .flags = 12}, {.id = goblin, .flags = 1}, {.id = 10, .required_expansion = 1}}};
    out.classes = Table<ChrClass>{{{.id = warrior}, {.id = death_knight, .required_expansion = 2}, {.id = mage}}};
    out.combinations = Table<CharBaseInfo>{
        {{0, human, warrior}, {1, human, mage}, {2, dwarf, warrior}, {3, dwarf, mage}, {4, goblin, warrior},
         {5, human, 7}, {6, 12, warrior}, {7, 10, death_knight}}};
    return out;
}

struct Look
{
    Part part;
    std::uint8_t variation;
    std::uint8_t color;
    std::uint8_t flags;
    std::uint8_t sex = male;
    std::uint8_t race = human;
};

CharacterData with(Expansion version, std::vector<Look> const& looks, std::vector<std::uint8_t> const& facial_hairs = {0})
{
    auto out = some(version);
    std::vector<CharSection> sections;
    for (auto const& look : looks)
        sections.push_back({.id = static_cast<std::uint32_t>(sections.size() + 1), .race = look.race, .sex = look.sex, .part = look.part,
                            .variation = look.variation, .color = look.color, .flags = look.flags});
    out.sections = Table<CharSection>{std::move(sections)};
    std::vector<CharacterFacialHairStyle> styles;
    for (auto const variation : facial_hairs)
        styles.push_back({static_cast<std::uint32_t>(styles.size()), human, male, variation});
    out.facial_hairs = Table<CharacterFacialHairStyle>{std::move(styles)};
    return out;
}

bool man(CharacterData const& data, Appearance const& looks, std::uint8_t class_id = warrior)
{
    return looks_allowed(data, human, class_id, male, looks);
}

} // namespace

BOOST_AUTO_TEST_SUITE(character_rules)

BOOST_AUTO_TEST_CASE(races_and_classes)
{
    for (auto const version : versions)
        BOOST_TEST_CONTEXT(cm::link::to_string(version))
        {
            auto const data = some(version);
            BOOST_TEST(go_together(data, human, warrior));
            BOOST_TEST(go_together(data, human, mage));
            BOOST_TEST(go_together(data, dwarf, warrior));
            BOOST_TEST(go_together(data, 10, death_knight));
            BOOST_TEST(!go_together(data, human, death_knight)); // no such combination
            BOOST_TEST(!go_together(data, goblin, warrior));     // not a player's race
            BOOST_TEST(!go_together(data, human, 7));            // no such class in this version
            BOOST_TEST(!go_together(data, 12, warrior));         // nor such race
            BOOST_TEST(!go_together(data, 0, 0));
            BOOST_TEST(!go_together(data, 255, 255));
            // In 1.12.1's file, and never in its game.
            BOOST_TEST(go_together(data, dwarf, mage) == (version != Expansion::classic));

            BOOST_TEST(expansion_needed(data, human, warrior) == 0U);
            BOOST_TEST(expansion_needed(data, 10, warrior) == 1U);
            BOOST_TEST(expansion_needed(data, human, death_knight) == 2U);
            BOOST_TEST(expansion_needed(data, 10, death_knight) == 2U);
            BOOST_TEST(expansion_needed(data, 77, 77) == 0U);
        }
}

BOOST_AUTO_TEST_CASE(looks_before_wotlk)
{
    for (auto const version : {Expansion::classic, Expansion::tbc})
    {
        auto const data = with(version,
                               {{Part::skin, 0, 0, 0}, {Part::skin, 0, 1, 0}, {Part::skin, 0, 2, 1}, {Part::skin, 0, 3, 1},
                                {Part::skin, 0, 3, 0}, {Part::skin, 1, 4, 0}, {Part::face, 0, 0, 0}, {Part::face, 0, 2, 0}, {Part::face, 0, 3, 0},
                                {Part::face, 0, 4, 0}, {Part::face, 5, 1, 0}, {Part::hair, 2, 6, 0}, {Part::hair, 3, 6, 1}, {Part::facial_hair, 1, 6, 0},
                                {Part::facial_hair, 2, 6, 1}, {Part::facial_hair, 7, 6, 0}},
                               {0, 1, 2});
        BOOST_TEST(man(data, {.skin = 0, .face = 0, .hair_style = 2, .hair_color = 6, .facial_hair = 0})); // not drawn: allowed
        BOOST_TEST(man(data, {.skin = 1, .face = 5, .hair_style = 2, .hair_color = 6, .facial_hair = 1}));
        BOOST_TEST(man(data, {.skin = 3, .face = 0, .hair_style = 2, .hair_color = 6, .facial_hair = 0}));  // a creature's and a player's
        BOOST_TEST(!man(data, {.skin = 2, .face = 0, .hair_style = 2, .hair_color = 6, .facial_hair = 0})); // a creature's skin
        BOOST_TEST(!man(data, {.skin = 4, .face = 0, .hair_style = 2, .hair_color = 6, .facial_hair = 0})); // no such skin
        BOOST_TEST(!man(data, {.skin = 0, .face = 5, .hair_style = 2, .hair_color = 6, .facial_hair = 0})); // a face of another skin
        BOOST_TEST(!man(data, {.skin = 0, .face = 0, .hair_style = 2, .hair_color = 0, .facial_hair = 0})); // no such colour
        BOOST_TEST(!man(data, {.skin = 0, .face = 0, .hair_style = 3, .hair_color = 6, .facial_hair = 0})); // a creature's hair
        BOOST_TEST(!man(data, {.skin = 0, .face = 0, .hair_style = 6, .hair_color = 2, .facial_hair = 0})); // one for the other
        BOOST_TEST(!man(data, {.skin = 0, .face = 0, .hair_style = 2, .hair_color = 6, .facial_hair = 2})); // a creature's beard
        BOOST_TEST(!man(data, {.skin = 0, .face = 0, .hair_style = 2, .hair_color = 6, .facial_hair = 7})); // no such facial hair
        Appearance const good{.skin = 0, .face = 0, .hair_style = 2, .hair_color = 6, .facial_hair = 0};
        BOOST_TEST(!looks_allowed(data, human, warrior, female, good));
        BOOST_TEST(!looks_allowed(data, dwarf, warrior, male, good));
        BOOST_TEST(!looks_allowed(data, human, warrior, 2, good));
    }
}

BOOST_AUTO_TEST_CASE(looks_in_wotlk)
{
    // By their flags: 1 at creation, 2 at the barber's, 4 a death knight's, 8 a creature's, 16 the others'.
    auto const allowed = [](std::uint8_t flags, std::uint8_t class_id) {
        auto const data = with(Expansion::wotlk, {{Part::skin, 0, 0, flags}, {Part::face, 0, 0, flags}, {Part::hair, 0, 0, flags}});
        return man(data, {}, class_id);
    };
    for (unsigned flags = 0; flags < 32; ++flags)
        BOOST_TEST_CONTEXT("flags " << flags)
        {
            auto const f = static_cast<std::uint8_t>(flags);
            BOOST_TEST(allowed(f, warrior) == (flags == 1 || flags == 3 || flags == 17 || flags == 19));
            BOOST_TEST(allowed(f, death_knight) == (flags == 5 || flags == 7 || flags == 17 || flags == 19 || flags == 21 || flags == 23));
        }
    // Each part is looked at.
    std::vector<Look> const good{{Part::skin, 0, 0, 17}, {Part::face, 0, 0, 1}, {Part::hair, 0, 0, 17}, {Part::facial_hair, 0, 0, 17}};
    BOOST_TEST(man(with(Expansion::wotlk, good), {}));
    for (std::size_t part = 0; part < good.size(); ++part)
        for (std::uint8_t const flags : std::initializer_list<std::uint8_t>{4, 5, 6, 8, 18})
        {
            auto bad = good;
            bad[part].flags = flags;
            BOOST_TEST(!man(with(Expansion::wotlk, bad), {}), part << ", " << int{flags});
        }
    BOOST_TEST(!man(with(Expansion::wotlk, good), {}, death_knight)); // its faces are its own
}

BOOST_AUTO_TEST_CASE(what_it_wears)
{
    auto data = some(Expansion::wotlk);
    CharStartOutfit one{.id = 1, .race = human, .class_id = mage, .sex = female};
    one.items.fill(-1);
    one.displays.fill(-1);
    one.inventory_types.fill(-1);
    one.items[0] = 56;
    one.displays[0] = 12647;
    one.inventory_types[0] = 20;
    one.items[1] = 0;
    one.items[23] = 6948;
    auto other = one;
    other.id = 2;
    other.items[0] = 57;
    auto man_s = one;
    man_s.id = 0;
    man_s.sex = male;
    man_s.items[0] = 58;
    data.outfits = Table<CharStartOutfit>{{man_s, one, other}};
    BOOST_TEST((start_items(data, human, mage, female) == std::vector<StartItem>{{56, 12647, 20}, {6948, 0, 0}}));
    BOOST_TEST(start_items(data, human, mage, male).at(0).item == 58U);
    BOOST_TEST(start_items(data, human, warrior, male).empty());
    BOOST_TEST(start_items(data, dwarf, mage, male).empty());
}

BOOST_AUTO_TEST_CASE(skills)
{
    auto data = some(Expansion::wotlk);
    data.skill_rules = Table<SkillRaceClassInfo>{{{.id = 1, .skill = 95, .race_mask = 0, .class_mask = 0},
                                                  {.id = 2, .skill = 45, .race_mask = 1, .class_mask = 1 << 7, .flags = 1},
                                                  {.id = 3, .skill = 45, .race_mask = 0xFFFFFFFF, .class_mask = 0xFFFFFFFF, .flags = 2},
                                                  {.id = 4, .skill = 98, .race_mask = 1 << 2, .class_mask = 0},
                                                  {.id = 5, .skill = 6, .race_mask = 0, .class_mask = 1 << 7}}};
    auto const open_to = [&](std::uint8_t race, std::uint8_t class_id) {
        std::vector<std::uint32_t> ids;
        for (auto const* const rule : skills_open_to(data, race, class_id))
            ids.push_back(rule->id);
        return ids;
    };
    using Ids = std::vector<std::uint32_t>;
    BOOST_TEST((open_to(human, mage) == Ids{1, 2, 5})); // one rule a skill: the first
    BOOST_TEST((open_to(human, warrior) == Ids{1, 3}));
    BOOST_TEST((open_to(dwarf, warrior) == Ids{1, 3, 4}));
    BOOST_TEST((open_to(0, 0) == Ids{1}));
    BOOST_TEST((open_to(33, 40) == Ids{1}));
    BOOST_TEST(skill_rule(data, human, mage, 45)->id == 2U);
    BOOST_TEST(skill_rule(data, dwarf, mage, 45)->id == 3U);
    BOOST_TEST(skill_rule(data, human, warrior, 6) == nullptr);
    BOOST_TEST(skill_rule(data, human, warrior, 1) == nullptr);
}

BOOST_AUTO_TEST_SUITE_END()
