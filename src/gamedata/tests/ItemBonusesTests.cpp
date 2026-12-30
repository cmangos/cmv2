// SPDX-License-Identifier: MIT
// What the client knows of what an item adds (ItemBonuses.h), in the three versions.
#include "DataFixture.h"

#include "gamedata/ItemBonuses.h"

using namespace cm::gamedata;
using namespace cm::gamedata::test;

namespace
{

void fill(Data const& data, Expansion version)
{
    for (std::string const table : {"dbc_spell_item_enchantment", "dbc_item_random_properties", "dbc_item_set"})
        data.sql("DELETE FROM " + table);
    std::vector<Values> enchantments{
        {{"ID", 803}, {"Effect_0", 1}, {"EffectArg_0", 13897}}, // not in the order of the ids
        {{"ID", 2802}, {"Effect_0", 5}, {"EffectArg_0", 3}},    // agility, a suffix's share
        {{"ID", 3003}, {"Effect_0", 3}, {"EffectArg_0", 15806}, {"Effect_1", 5}, {"EffectPointsMin_1", 16}, {"EffectArg_1", 31}},
        {{"ID", 2829}, {"Effect_0", 3}, {"EffectArg_0", 32837}}};
    if (version != Expansion::classic)
        enchantments.back()["Condition_ID"] = 41; // a meta gem
    data.add("dbc_spell_item_enchantment", version, enchantments);
    data.add("dbc_item_random_properties", version, {{{"ID", 757}, {"Enchantment_0", 803}, {"Enchantment_4", 3003}}});
    data.add("dbc_item_set", version,
             {{{"ID", 559}, {"SetSpellID_7", 32106}, {"SetThreshold_7", 2}, {"RequiredSkill", 197}, {"RequiredSkillRank", 350}}});
    if (version == Expansion::classic)
        return;
    data.sql("DELETE FROM dbc_item_random_suffix; DELETE FROM dbc_rand_prop_points;");
    data.add("dbc_item_random_suffix", version, {{{"ID", 13}, {"Enchantment_1", 2802}, {"AllocationPct_1", 6666}}});
    data.add("dbc_rand_prop_points", version, {{{"ID", 90}, {"Good_1", 31}, {"Superior_2", 40}, {"Epic_0", 64}}});
    data.sql("DELETE FROM dbc_gem_properties; DELETE FROM dbc_spell_item_enchantment_condition;");
    data.add("dbc_gem_properties", version, {{{"ID", 7}, {"Enchant_ID", 2829}, {"Type", 1}}, {{"ID", 5}, {"Enchant_ID", 3003}, {"Type", 10}}});
    data.add("dbc_spell_item_enchantment_condition", version,
             {{{"ID", 41}, {"Lt_operandType_0", 4}, {"Operator_0", 3}, {"Rt_operandType_0", 3}, {"Lt_operandType_1", 2}, {"Operator_1", 5}, {"Rt_operand_1", 2}}});
    if (version != Expansion::wotlk)
        return;
    data.sql("DELETE FROM dbc_scaling_stat_distribution; DELETE FROM dbc_scaling_stat_values;");
    data.add("dbc_scaling_stat_distribution", version, {{{"ID", 9}, {"StatID_0", 4}, {"StatID_1", -1}, {"Bonus_0", 5000}, {"Maxlevel", 80}}});
    data.add("dbc_scaling_stat_values", version, {{{"ID", 200}, {"Charlevel", 80}, {"ShoulderBudget", 97}, {"WandDPS", 220}, {"PlateChestArmor", 2093}}});
}

} // namespace

BOOST_AUTO_TEST_SUITE(item_bonuses)

BOOST_AUTO_TEST_CASE(every_version)
{
    using enum ItemEnchantment::Kind;
    for (auto const version : versions)
        BOOST_TEST_CONTEXT(cm::link::to_string(version))
        {
            bool const classic = version == Expansion::classic;
            Data const data;
            fill(data, version);
            auto client = data.open(version);
            BOOST_TEST_REQUIRE(client.has_value(), (client ? "" : client.error()));
            auto const book = ItemBonuses::read(*client);
            BOOST_TEST_REQUIRE(book.has_value(), (book ? "" : book.error()));
            BOOST_TEST((book->version == version));
            BOOST_TEST(book->enchantments.find(0) == nullptr);
            BOOST_TEST(book->enchantments.find(804) == nullptr);
            BOOST_TEST((book->enchantments.find(803)->kinds[0] == combat_spell));
            BOOST_TEST(book->enchantments.find(803)->arguments[0] == 13897U);
            BOOST_TEST((book->enchantments.find(3003)->kinds[1] == stat));
            BOOST_TEST(book->enchantments.find(3003)->amounts[1] == 16);
            BOOST_TEST(book->enchantments.find(2829)->condition == (classic ? 0U : 41U));
            BOOST_TEST(book->properties.find(757)->enchantments[0] == 803U);
            BOOST_TEST(book->properties.find(757)->enchantments[4] == 3003U);
            BOOST_TEST((book->suffixes.find(13) != nullptr) == !classic);
            if (!classic)
                BOOST_TEST(book->suffixes.find(13)->shares[1] == 6666U);
            BOOST_TEST(book->suffix_points(90, 2, 3) == (classic ? 0U : 31U)); // shoulders, uncommon
            BOOST_TEST(book->suffix_points(90, 3, 2) == (classic ? 0U : 40U)); // a neck, rare
            BOOST_TEST(book->suffix_points(90, 4, 1) == (classic ? 0U : 64U)); // a helm, epic
            for (auto const& [level, quality, where] : std::initializer_list<std::array<std::uint8_t, 3>>{{90, 1, 3}, {90, 5, 3}, {91, 2, 3}, {90, 2, 18}, {90, 2, 0}, {90, 2, 255}})
                BOOST_TEST(book->suffix_points(level, quality, where) == 0U);
            BOOST_TEST(book->sets.find(559)->spells[7] == 32106U);
            BOOST_TEST(int{book->sets.find(559)->pieces[7]} == 2);
            BOOST_TEST(book->sets.find(559)->required_skill == 197U);
            BOOST_TEST(book->sets.find(1) == nullptr);
            BOOST_TEST(book->gem_colors(2829) == (classic ? 0U : GemProperties::meta));
            BOOST_TEST(book->gem_colors(3003) == (classic ? 0U : GemProperties::red | GemProperties::blue));
            BOOST_TEST(book->gem_colors(803) == 0U);
            BOOST_TEST(book->gem_colors(0) == 0U);
            auto const* const asked = book->gem_conditions.find(41);
            BOOST_TEST((asked != nullptr) == !classic);
            if (asked != nullptr)
            {
                BOOST_TEST((asked->operators[0] == GemCondition::Operator::more));
                BOOST_TEST(int{asked->right[0]} == 3);
                BOOST_TEST((asked->operators[1] == GemCondition::Operator::at_least));
                BOOST_TEST(asked->numbers[1] == 2U);
            }
            BOOST_TEST(book->scaling_points.size() == (version == Expansion::wotlk ? 1U : 0U));
            if (version == Expansion::wotlk)
            {
                BOOST_TEST(book->scaling_bonuses.find(9)->kinds[1] == -1);
                BOOST_TEST(book->scaling_bonuses.find(9)->shares[0] == 5000U);
                BOOST_TEST(book->scaling_points.find(200)->shoulder == 97U);
                BOOST_TEST(book->scaling_points.find(200)->wand_damage == 220U);
                BOOST_TEST(book->scaling_points.find(200)->plate_chest == 2093U);
            }
        }
}

BOOST_AUTO_TEST_CASE(what_is_malformed_is_refused)
{
    for (auto const version : versions)
        BOOST_TEST_CONTEXT(cm::link::to_string(version))
        {
            std::vector<std::pair<std::string, std::string>> wrong{
                {"UPDATE dbc_spell_item_enchantment SET Effect_0 = 300 WHERE ID = 803", "dbc_spell_item_enchantment"},
                {"UPDATE dbc_item_set SET SetThreshold_7 = 300", "dbc_item_set"},
                {"UPDATE dbc_item_set SET RequiredSkill = -1", "dbc_item_set"}};
            if (version != Expansion::classic)
                wrong.emplace_back("UPDATE dbc_rand_prop_points SET Good_1 = 70000", "dbc_rand_prop_points");
            for (auto const& [change, table] : wrong)
            {
                Data const data;
                fill(data, version);
                data.sql(change);
                auto client = data.open(version);
                BOOST_TEST_REQUIRE(client.has_value(), (client ? "" : client.error()));
                auto const book = ItemBonuses::read(*client);
                BOOST_TEST_REQUIRE(!book.has_value(), change);
                says(book.error(), table);
            }
        }
}

BOOST_AUTO_TEST_SUITE_END()
