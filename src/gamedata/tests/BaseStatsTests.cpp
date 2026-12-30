// SPDX-License-Identifier: MIT
// What a race, a class and a level give (BaseStats.h): the lines of the files, what is wrong with them, then the files that
// come with the server, against characters of the official servers and against the table of the new characters.
#include "gamedata/BaseStats.h"
#include "gamedata/StartStats.h"

#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <string>

using namespace cm;
using gamedata::BaseStat;
using gamedata::BaseStats;
using link::Expansion;

namespace
{

constexpr auto versions = {Expansion::classic, Expansion::tbc, Expansion::wotlk};

struct Files
{
    std::string attributes = "race * 1 -3 3 -2 3 -3 # a human\nrace wotlk 2 0 0 -1 0 -1\n";
    std::string pools;
    std::string experience;

    // A warrior and a mage, whole.
    Files()
    {
        for (int level = 1; level <= 80; ++level)
        {
            auto const l = std::to_string(level);
            attributes += "class * 1,8 " + l + " 2" + l + " ~17 24 17 23\n";
            pools += "* 1 " + l + " ~" + std::to_string(20 * level) + " 0\n* 8 " + l + " 32 " + std::to_string(100 * level) + "\n";
            experience += "* " + l + " ~" + std::to_string(400 * level) + "\n";
        }
    }
    [[nodiscard]] cm::expected<BaseStats, std::string> parse(Expansion version) const
    {
        return BaseStats::parse({.attributes = attributes, .pools = pools, .experience = experience}, version);
    }
};

void refused(Files const& files, std::string const& what)
{
    auto const read = files.parse(Expansion::wotlk);
    BOOST_TEST_REQUIRE(!read.has_value(), what);
    BOOST_TEST(read.error().contains(what), read.error());
}

std::string without(std::string text, std::string const& line)
{
    auto const at = text.find(line);
    BOOST_TEST_REQUIRE(at != std::string::npos, line);
    return text.erase(at, text.find('\n', at) + 1 - at);
}

BaseStats ours(Expansion version)
{
    auto read = BaseStats::read(std::filesystem::path{CM_TABLES}, version);
    BOOST_TEST_REQUIRE(read.has_value(), (read ? "" : read.error()));
    return std::move(*read);
}

} // namespace

BOOST_AUTO_TEST_SUITE(base_stats)

BOOST_AUTO_TEST_CASE(a_race_is_added_to_a_class)
{
    for (auto const version : versions)
    {
        auto const read = Files{}.parse(version);
        BOOST_TEST_REQUIRE(read.has_value(), (read ? "" : read.error()));
        BOOST_TEST((read->of(1, 1, 5) == BaseStat{{22, 20, 22, 20, 20}, 100, 0}));
        BOOST_TEST((read->of(1, 8, 5) == BaseStat{{22, 20, 22, 20, 20}, 32, 500}));
        BOOST_TEST(read->of(2, 8, 5).has_value() == (version == Expansion::wotlk));
        int const last = version == Expansion::classic ? 60 : version == Expansion::tbc ? 70 : 80;
        BOOST_TEST(read->of(1, 1, static_cast<std::uint8_t>(last)).has_value());
        BOOST_TEST(!read->of(1, 1, static_cast<std::uint8_t>(last + 1)).has_value());
        for (auto const& [race, class_id, level] : std::initializer_list<std::array<std::uint8_t, 3>>{{1, 1, 0}, {0, 1, 1}, {3, 1, 1}, {255, 1, 1}, {1, 0, 1}, {1, 2, 1}, {1, 255, 1}})
            BOOST_TEST(!read->of(race, class_id, level).has_value());
        BOOST_TEST(read->experience(10) == 4000U);
        BOOST_TEST(read->experience(static_cast<std::uint8_t>(last)) == 0U); // the last level goes nowhere
        BOOST_TEST(read->experience(0) == 0U);
        BOOST_TEST(read->experience(255) == 0U);
    }
}

BOOST_AUTO_TEST_CASE(a_line_that_is_wrong_is_named)
{
    for (std::string const line : {"race", "race * 1 1 1 1 1", "race * 1 1 1 1 1 1 1", "race cata 1 1 1 1 1 1", "race * 40 1 1 1 1 1", "race * 3 1 1 1 1 20000",
                                   "race * 1 1 1 1 1 1", "class * 1 0 1 1 1 1 1", "class * 1 5 1 1 1 1 1", "class * 2 5 0 1 1 1 1", "class * 2 5 x 1 1 1 1",
                                   "class * 2 5 ~ 1 1 1 1", "clas * 2 5 1 1 1 1 1"})
    {
        Files files;
        files.attributes += line + "\n";
        refused(files, "base attributes: line 83: ");
    }
    for (std::string const line : {"* 1", "* 1 1 20 0", "* 2 1 0 0", "* 2 1 20 -1", "* 2 1 20 0 0", "* 2 300 20 0", "* 2 1 99999999 0"})
    {
        Files files;
        files.pools += line + "\n";
        refused(files, "base health and mana: line 161: ");
    }
    for (std::string const line : {"* 1", "* 1 400", "* 0 400", "* 5 0", "* 5 -3", "* 5 3 3", "* 5 9999999999"})
    {
        Files files;
        files.experience += line + "\n";
        refused(files, "experience: line 81: ");
    }
}

BOOST_AUTO_TEST_CASE(a_level_that_lacks_is_named)
{
    Files files;
    files.attributes = without(files.attributes, "class * 1,8 44 ");
    refused(files, "no attributes for the class 1 at level 44");
    files = {};
    files.pools = without(files.pools, "* 8 12 ");
    refused(files, "no health for the class 8 at level 12");
    files = {};
    files.experience = without(files.experience, "* 79 ");
    refused(files, "no experience for the level 79");
    files = {};
    files.attributes.clear();
    files.pools.clear();
    refused(files, "no race or no class for this version");
    BOOST_TEST(!BaseStats::read("nowhere", Expansion::tbc).has_value());
}

BOOST_AUTO_TEST_CASE(our_files_give_official_characters)
{
    // Naked, as their clients were told; one of each time. The passives that raise an attribute are not in it.
    auto const classic = ours(Expansion::classic);
    BOOST_TEST((classic.of(6, 1, 5) == BaseStat{{33, 18, 28, 15, 23}, 56, 0}));   // a tauren warrior
    BOOST_TEST((classic.of(5, 8, 8) == BaseStat{{20, 19, 23, 29, 35}, 117, 161})); // an undead mage
    BOOST_TEST((classic.of(6, 3, 60)->attributes == std::array<std::uint16_t, 5>{60, 120, 92, 60, 72}));
    BOOST_TEST(!classic.of(11, 7, 1).has_value());
    auto const tbc = ours(Expansion::tbc);
    BOOST_TEST((tbc.of(3, 3, 60) == BaseStat{{57, 121, 93, 64, 69}, 1467, 1720})); // a dwarf hunter
    BOOST_TEST((tbc.of(7, 8, 70)->attributes == std::array<std::uint16_t, 5>{28, 42, 50, 154, 145}));
    BOOST_TEST((tbc.of(11, 7, 40) == BaseStat{{59, 37, 62, 62, 69}, 570, 975}));
    BOOST_TEST(!tbc.of(1, 6, 55).has_value());
    // 3.3 changed the races.
    auto const wotlk = ours(Expansion::wotlk);
    BOOST_TEST((wotlk.of(1, 1, 1) == BaseStat{{23, 20, 22, 20, 20}, 20, 0}));
    BOOST_TEST((wotlk.of(2, 7, 1) == BaseStat{{24, 17, 22, 18, 24}, 29, 55}));
    BOOST_TEST((wotlk.of(8, 7, 80) == BaseStat{{121, 76, 136, 124, 144}, 6960, 4396}));
    BOOST_TEST((wotlk.of(3, 3, 1)->attributes == std::array<std::uint16_t, 5>{25, 19, 22, 19, 20}));
    BOOST_TEST(!wotlk.of(1, 6, 54).has_value());
    BOOST_TEST(wotlk.of(1, 6, 55)->health == 1359U);

    BOOST_TEST(classic.experience(24) == 31700U);
    BOOST_TEST(tbc.experience(24) == 27200U); // less since 2.3
    BOOST_TEST(tbc.experience(69) == 779700U);
    BOOST_TEST(wotlk.experience(69) == 717000U);
    BOOST_TEST(wotlk.experience(79) == 1670800U);
}

// The two tables say the same of a new character: its health is that of its class, and what its stamina gives; its mana likewise.
BOOST_AUTO_TEST_CASE(our_files_agree_on_the_new_characters)
{
    auto const starts = gamedata::StartStats::read(std::filesystem::path{CM_TABLES} / "start_stats.txt");
    BOOST_TEST_REQUIRE(starts.has_value(), (starts ? "" : starts.error()));
    auto const pool = [](std::uint32_t attribute, std::uint32_t each) { return std::min(attribute, 20U) + (attribute - std::min(attribute, 20U)) * each; };
    std::size_t seen = 0;
    for (auto const version : versions)
    {
        auto const bases = ours(version);
        for (std::uint8_t race = 1; race < 12; ++race)
            for (std::uint8_t class_id = 1; class_id < 12; ++class_id)
            {
                auto const start = starts->of(version, race, class_id);
                auto const base = bases.of(race, class_id, 1);
                if (!start || !base)
                    continue;
                ++seen;
                BOOST_TEST_CONTEXT(link::to_string(version) << ", race " << int{race} << ", class " << int{class_id})
                {
                    // A tauren has a twentieth more health: since 3.3.5a it is in the base, before of the whole; a gnome of
                    // intellect.
                    bool const wotlk = version == Expansion::wotlk;
                    auto health = race == 6 && wotlk ? base->health * 21 / 20 : base->health;
                    health += pool(base->attributes[2], 10);
                    if (race == 6 && !wotlk)
                        health = (health * 21 + 10) / 20; // to the nearest
                    auto const intellect = race == 7 ? base->attributes[3] * 21U / 20U : base->attributes[3];
                    BOOST_TEST(start->health == health);
                    BOOST_TEST(start->mana == (base->mana == 0 ? 0 : base->mana + pool(intellect, 15)));
                    BOOST_TEST(start->next_level == bases.experience(1));
                }
            }
    }
    BOOST_TEST(seen > 100U);
}

BOOST_AUTO_TEST_SUITE_END()
