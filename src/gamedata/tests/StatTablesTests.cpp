// SPDX-License-Identifier: MIT
// What a point of an attribute or of a rating is worth (StatTables.h): from tables made here, without them, and what is
// missing or no number.
#include "DataFixture.h"

#include "gamedata/StatTables.h"

#include <algorithm>
#include <limits>
#include <tuple>

using namespace cm::gamedata;
using namespace cm::gamedata::test;

namespace
{

struct Rows
{
    std::string table;
    std::size_t count = 0;
    double value = 0;
    std::int64_t first = 0;
};
std::vector<Rows> const all_rows{
    {"dbc_gt_chance_to_melee_crit_base", 11, 0},       {"dbc_gt_chance_to_melee_crit", 1100, 0.0005},
    {"dbc_gt_chance_to_spell_crit_base", 11, 0},       {"dbc_gt_chance_to_spell_crit", 1100, 0.0002},
    {"dbc_gt_oct_regen_hp", 1100, 0.2},                {"dbc_gt_regen_hp_per_spt", 1100, 0.1},
    {"dbc_gt_regen_mp_per_spt", 1100, 0.01},           {"dbc_gt_combat_ratings", 3200, 10},
    {"dbc_gt_oct_class_combat_rating_scalar", 352, 1, 1}};

void fill(Data const& data, Expansion version)
{
    if (version == Expansion::classic)
        return;
    for (auto const& rows : all_rows)
    {
        if (rows.table.ends_with("scalar") && version != Expansion::wotlk)
            continue;
        data.sql("DELETE FROM " + rows.table + " WHERE expansion_mask = " + std::to_string(mask_of(version)));
        std::vector<Values> out;
        for (std::size_t row = 0; row < rows.count; ++row)
            out.push_back({{"ID", rows.first + static_cast<std::int64_t>(row)}, {"Data", rows.value}});
        data.add(rows.table, version, out);
    }
}
void put(Data const& data, Expansion version, std::string const& table, std::size_t id, std::string const& value)
{
    data.sql("UPDATE " + table + " SET Data = " + value + " WHERE ID = " + std::to_string(id) +
             " AND expansion_mask = " + std::to_string(mask_of(version)));
}

cm::expected<StatTables, std::string> read(Data const& data, Expansion version)
{
    auto client = data.open(version);
    BOOST_TEST_REQUIRE(client.has_value(), (client ? "" : client.error()));
    return StatTables::read(*client);
}

} // namespace

BOOST_AUTO_TEST_SUITE(stat_tables)

BOOST_AUTO_TEST_CASE(every_version)
{
    auto const close_enough = boost::test_tools::tolerance(1.0e-6);
    for (auto const version : versions)
        BOOST_TEST_CONTEXT(cm::link::to_string(version))
        {
            Data const data;
            fill(data, version);
            if (version != Expansion::classic)
            {
                // A mage of level 10.
                put(data, version, "dbc_gt_chance_to_melee_crit_base", 7, "0.03");
                put(data, version, "dbc_gt_chance_to_melee_crit", 709, "0.001");
                put(data, version, "dbc_gt_chance_to_spell_crit_base", 7, "0.01");
                put(data, version, "dbc_gt_oct_regen_hp", 709, "0.4");
                put(data, version, "dbc_gt_combat_ratings", 209, "5.0"); // dodge
            }
            auto const tables = read(data, version);
            BOOST_TEST_REQUIRE(tables.has_value(), (tables ? "" : tables.error()));
            BOOST_TEST(tables->known());
            BOOST_TEST(int{tables->max_level()} == (version == Expansion::classic ? 60 : version == Expansion::tbc ? 70 : 80));
            auto const& mage = tables->at(8, 10);
            if (version == Expansion::classic)
            {
                BOOST_TEST(mage.ratings[rating::dodge] == 0.0);
                BOOST_TEST(mage.dodge_base == 3.25);
            }
            else
            {
                BOOST_TEST(mage.melee_crit == 0.1, close_enough);
                BOOST_TEST(mage.spell_crit_base == 1.0, close_enough);
                BOOST_TEST(mage.health_regen_low == 0.3, close_enough); // three quarters
                BOOST_TEST(mage.ratings[rating::dodge] == 0.2, close_enough);
                // 2.4.3: it dodges as it strikes.
                BOOST_TEST(mage.dodge_base == (version == Expansion::tbc ? 3.0 : 3.6587), close_enough);
                BOOST_TEST((mage.ratings[rating::armor_penetration] != 0.0) == (version == Expansion::wotlk));
            }
            // A level or a class out of the version's: the nearest level, nothing.
            BOOST_TEST((tables->at(8, 255) == tables->at(8, tables->max_level())));
            BOOST_TEST((tables->at(8, 0) == tables->at(8, 1)));
            BOOST_TEST((tables->at(200, 10) == ClassLevel{}));
        }
}

BOOST_AUTO_TEST_CASE(a_class_makes_more_of_a_rating)
{
    Data const data;
    fill(data, Expansion::wotlk);
    // The first row has the number 1: this is the paladin's melee haste.
    put(data, Expansion::wotlk, "dbc_gt_oct_class_combat_rating_scalar", 32 + rating::haste_melee + 1, "1.3");
    auto const tables = read(data, Expansion::wotlk);
    BOOST_TEST_REQUIRE(tables.has_value(), (tables ? "" : tables.error()));
    auto const close_enough = boost::test_tools::tolerance(1.0e-6);
    BOOST_TEST(tables->at(2, 80).ratings[rating::haste_melee] == 0.13, close_enough);
    BOOST_TEST(tables->at(2, 80).ratings[rating::haste_ranged] == 0.1, close_enough);
    BOOST_TEST(tables->at(1, 80).ratings[rating::haste_melee] == 0.1, close_enough);
}

// What a point of agility gives of dodge, against its critical strikes: read on official characters.
BOOST_AUTO_TEST_CASE(a_hunter_dodges_less_and_less)
{
    auto const close_enough = boost::test_tools::tolerance(1.0e-6);
    ClientRates const rates{.melee_crit = 0.001};
    for (auto const& [class_id, level, of_crit] :
         std::initializer_list<std::tuple<int, int, double>>{{3, 1, 1.6}, {3, 38, 1.318}, {3, 59, 1.214}, {3, 80, 1.11}, {9, 5, 1.246}, {9, 80, 0.97}, {4, 1, 2.0}, {4, 80, 2.0}})
        BOOST_TEST(class_level(Expansion::wotlk, static_cast<std::uint8_t>(class_id), static_cast<std::uint8_t>(level), rates).dodge == 0.1 * of_crit / 1.15, close_enough);
    BOOST_TEST(class_level(Expansion::tbc, 3, 1, rates).dodge == 0.16, close_enough);
    BOOST_TEST(class_level(Expansion::wotlk, 1, 80, rates).dodge_most > 88.0);
    BOOST_TEST(class_level(Expansion::tbc, 1, 70, rates).dodge_most == 0.0); // it has no such limit
    BOOST_TEST((class_level(Expansion::wotlk, 12, 80, rates) == ClassLevel{}));
}

BOOST_AUTO_TEST_CASE(without_the_client)
{
    for (auto const version : versions)
    {
        auto const tables = StatTables::without_client(version);
        BOOST_TEST(tables.known() == (version == Expansion::classic));
        BOOST_TEST((tables.at(8, 10) == ClassLevel{}) == (version != Expansion::classic));
    }
}

BOOST_AUTO_TEST_CASE(what_is_missing_is_named)
{
    for (auto const version : {Expansion::tbc, Expansion::wotlk})
        BOOST_TEST_CONTEXT(cm::link::to_string(version))
        {
            for (auto const& rows : all_rows)
            {
                if (rows.table.ends_with("scalar") && version != Expansion::wotlk)
                    continue;
                Data const data;
                fill(data, version);
                BOOST_TEST_REQUIRE(read(data, version).has_value());
                put(data, version, rows.table, 5, "1.0e30");
                auto got = read(data, version);
                BOOST_TEST_REQUIRE(!got.has_value(), rows.table);
                says(got.error(), rows.table + ": the row 5 is not a number the game uses");
                data.sql("UPDATE " + rows.table + " SET ID = 9999 WHERE ID = 5 AND expansion_mask = " + std::to_string(mask_of(version)));
                got = read(data, version);
                BOOST_TEST_REQUIRE(!got.has_value(), rows.table);
                says(got.error(), rows.table + ": the row 5 is not there");
            }
            Data const data;
            fill(data, version);
            put(data, version, "dbc_gt_combat_ratings", 5, "0.0"); // nothing is divided by 0
            auto const got = read(data, version);
            BOOST_TEST_REQUIRE(!got.has_value());
            says(got.error(), "the rating 0 at level 6 is worth nothing");
        }
}

BOOST_AUTO_TEST_SUITE_END()
