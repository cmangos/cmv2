// SPDX-License-Identifier: MIT
// The small tables beside the spells: read, in each version, with what a version has not.
#include "gamedata/SpellTables.h"
#include "gamedata/tests/DataFixture.h"

#include <boost/test/unit_test.hpp>

using namespace cm::gamedata;
using cm::gamedata::test::Data;
using cm::link::Expansion;

BOOST_AUTO_TEST_SUITE(spell_tables)

BOOST_AUTO_TEST_CASE(read_in_each_version)
{
    Data const data;
    for (auto const version : test::versions)
    {
        bool const wotlk = version == Expansion::wotlk;
        data.add("dbc_spell", version, {{{"ID", 133}, {"CastingTimeIndex", 16}, {"RangeIndex", 6}}, {{"ID", 8690}}});
        data.add("dbc_spell_cast_times", version, {{{"ID", 33}, {"Base", 5125}, {"PerLevel", -125}, {"Minimum", 3000}}});
        data.add("dbc_spell_duration", version, {{{"ID", 427}, {"Duration", -600000}, {"DurationPerLevel", 60000}, {"MaxDuration", 600000}}});
        data.add("dbc_spell_radius", version, {{{"ID", 8}, {"Radius", 5.0}, {"RadiusMax", 5.0}}});
        test::Values range{{"ID", 6}, {"RangeMin_0", 1.0}, {"RangeMax_0", 20.0}, {"Flags", 2}};
        if (wotlk)
        {
            range["RangeMin_1"] = 2.0;
            range["RangeMax_1"] = 40.0;
        }
        data.add("dbc_spell_range", version, {range});
        data.add("dbc_spell_category", version, {{{"ID", 351}, {"Flags", 2}}});
        data.add("dbc_spell_shapeshift_form", version, {{{"ID", 17}, {"Flags", 7}, {"CreatureType", -1}}});
        data.add("dbc_skill_line_ability", version,
                 {{{"ID", 9}, {"SkillLine", 8}, {"Spell", 133}, {"ClassMask", 128}},
                  {{"ID", 4}, {"SkillLine", 777}, {"Spell", 8690}},
                  {{"ID", 7}, {"SkillLine", 6}, {"Spell", 133}, {"ClassMask", 256}}});
        if (wotlk)
        {
            data.add("dbc_spell_rune_cost", version, {{{"ID", 221}, {"Unholy", 1}, {"RunicPower", 100}}});
            data.add("dbc_spell_difficulty", version,
                     {{{"ID", 12}, {"DifficultySpellID_0", 133}, {"DifficultySpellID_1", 134}, {"DifficultySpellID_2", -1}}});
        }
        auto client = ClientData::open(data.root(), version);
        BOOST_TEST_REQUIRE(client.has_value(), (client ? "" : client.error()));
        auto const read = SpellData::read(*client);
        BOOST_TEST_REQUIRE(read.has_value(), (read ? "" : read.error()));
        BOOST_TEST((read->version == version));
        BOOST_TEST(read->client.size() == 2U);
        BOOST_TEST(read->corrected.size() == 0U); // no correction yet
        BOOST_TEST(read->find(133)->casting_time_index == 16);
        BOOST_TEST(read->find(134) == nullptr);
        BOOST_TEST(read->cast_times.find(33)->per_level == -125);
        BOOST_TEST(read->durations.find(427)->base == -600000);
        BOOST_TEST(read->radii.find(8)->base == 5);
        auto const* const how_far = read->ranges.find(6);
        BOOST_TEST(how_far->most == 20);
        BOOST_TEST(how_far->most_friend == (wotlk ? 40 : 20)); // before 3.3.5a, one for both
        BOOST_TEST(how_far->least_friend == (wotlk ? 2 : 1));
        BOOST_TEST(read->categories.find(351)->flags == SpellCategory::every_spell);
        BOOST_TEST(read->forms.find(17)->creature_type == -1);
        BOOST_TEST(read->rune_costs.size() == (wotlk ? 1U : 0U));
        auto const fireball = read->abilities_of(133);
        BOOST_TEST_REQUIRE(fireball.size() == 2U);
        BOOST_TEST(fireball[0]->skill == 6U); // by id
        BOOST_TEST(fireball[1]->skill == 8U);
        BOOST_TEST(read->abilities_of(8690).size() == 1U);
        BOOST_TEST(read->abilities_of(1).empty());
        BOOST_TEST(read->memory() > 0U);

        Spell easy;
        easy.id = 133;
        easy.difficulty = 12;
        BOOST_TEST(read->in_difficulty(easy, 1) == (wotlk ? 134U : 133U));
        BOOST_TEST(read->in_difficulty(easy, 2) == 133U);
        BOOST_TEST(read->in_difficulty(easy, 4) == 133U);
    }
}

// What the server changes is over the client's, which stays as it is.
BOOST_AUTO_TEST_CASE(a_correction_is_a_layer)
{
    SpellData data;
    std::vector<Spell> client(2);
    client[0].id = 1;
    client[0].recovery_time = 10;
    client[1].id = 2;
    data.client = Table<Spell>{client};
    BOOST_TEST(data.find(1)->recovery_time == 10U);
    client.resize(1);
    client[0].recovery_time = 20;
    data.corrected = Table<Spell>{client};
    BOOST_TEST(data.find(1)->recovery_time == 20U);
    BOOST_TEST(data.client.find(1)->recovery_time == 10U);
    BOOST_TEST(data.find(2) == data.client.find(2));
    BOOST_TEST(correct(Expansion::tbc, data.client).value().empty());
}

BOOST_AUTO_TEST_SUITE_END()
