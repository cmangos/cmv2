// SPDX-License-Identifier: MIT
#include "game/combat/Damage.h"
#include "game/combat/PowerShares.h"

#include <boost/test/unit_test.hpp>

#include <string>

using namespace cm::combat;
using cm::link::Expansion;

BOOST_AUTO_TEST_SUITE(power_shares)

namespace
{

cm::gamedata::Spell spell_of(std::uint32_t id)
{
    cm::gamedata::Spell spell;
    spell.id = id;
    spell.defense_type = 1;
    spell.school_mask = 4;
    return spell;
}

} // namespace

BOOST_AUTO_TEST_CASE(the_text)
{
    auto const read = read_power_shares("# a remark\n"
                                        "\n"
                                        "tbc,classic 116 2 0.814 0 0 # Frostbolt\n"
                                        "wotlk 2098 1 0.5 0.01/0.03/0.06/0.09/0.12/0.15 0.04\n");
    BOOST_REQUIRE_MESSAGE(read, (read ? std::string{} : read.error()));
    for (auto const version : {0U, 1U})
    {
        BOOST_TEST(read->at(version).size() == 1U);
        BOOST_REQUIRE(read->at(version).find(116, 1) != nullptr);
        BOOST_TEST((*read->at(version).find(116, 1) == PowerShares::Row{.spell = 0.814}));
        BOOST_TEST(read->at(version).find(116, 0) == nullptr);
        BOOST_TEST(read->at(version).find(116, 3) == nullptr);
        BOOST_TEST(read->at(version).find(115, 4) == nullptr); // of nobody else
    }
    BOOST_TEST((*read->at(2).find(2098, 0) == PowerShares::Row{.spell = 0.5, .attack = 0.01, .with_points = {0.03, 0.06, 0.09, 0.12, 0.15}, .dice = 0.04}));
    BOOST_TEST(read_power_shares("")->at(0).empty());

    for (std::string const wrong : {"tbc 116 2 0.8 0", "tbc 116 2 0.8 0 0 0", "tbc 116 0 0.8 0 0", "tbc 116 4 0.8 0 0", "tbc 0 1 0.8 0 0", "retail 116 1 0.8 0 0", "tbc 116 1 -0.8 0 0",
             "tbc 116 1 11 0 0", "tbc 116 1 0 0/1 0", "tbc 116 1 0 0/1/1/1/1/1/1 0", "tbc 116 1 0 0/1/1/1/1/ 0", "tbc 116 1 0 0/1/1/1/1/x 0", "tbc 116 1 0 x 0", "tbc 116 1 0 0 0",
             "tbc 116 1 1 0 0\ntbc 116 1 1 0 0"})
        BOOST_TEST(!read_power_shares(wrong).has_value(), wrong);
    BOOST_TEST(read_power_shares("\ntbc 1 1 1 0 0\nno").error().starts_with("line 3"));
}

BOOST_AUTO_TEST_CASE(what_an_effect_gets)
{
    PowerShares shares;
    auto const spell = spell_of(100);
    // Nobody gave the table: unknown, and not 0.
    BOOST_TEST((power_share(Expansion::classic, shares, spell, 0) == std::nullopt));
    BOOST_TEST((power_share(Expansion::tbc, shares, spell, 0) == std::nullopt));

    shares.set(100, 1, {.spell = 0.3, .attack = 0.1});
    shares.set(100, 3, {.spell = 0.3});
    BOOST_TEST(shares.size() == 1U);
    BOOST_TEST((power_share(Expansion::tbc, shares, spell, 1) == PowerShare{0.3, 0.1, 0.1}));
    BOOST_TEST((power_share(Expansion::tbc, shares, spell, 1, 5) == PowerShare{0.3, 0.1, 0.1}));
    // The table is there, not the effect, nor the spell: nothing is added to them.
    BOOST_TEST((power_share(Expansion::tbc, shares, spell, 0) == PowerShare{}));
    BOOST_TEST((power_share(Expansion::classic, shares, spell_of(101), 1) == PowerShare{}));
    BOOST_TEST((power_share(Expansion::tbc, shares, spell, 3) == std::nullopt));
    BOOST_TEST((power_share(Expansion::wotlk, shares, spell, 3) == std::nullopt));
}

BOOST_AUTO_TEST_CASE(combo_points)
{
    PowerShares shares;
    shares.set(100, 0, {.attack = 0.5, .with_points = {0.015, 0.024, 0.03, 0.034, 0.0375}});
    shares.set(200, 0, {.with_points = {0.03, 0.06, 0.09, 0.12, 0.15}, .dice = 0.04});
    auto const attack = [&](std::uint32_t id, std::uint8_t points) { return power_share(Expansion::wotlk, shares, spell_of(id), 0, points).value(); };
    auto const close = boost::test_tools::tolerance(1e-12);
    BOOST_TEST(attack(100, 0).attack == 0.5, close);
    BOOST_TEST(attack(100, 1).attack == 0.515, close);
    BOOST_TEST(attack(100, 5).attack == 0.5375, close);
    BOOST_TEST(attack(100, 5).attack_most == 0.5375, close);
    BOOST_TEST(attack(100, 9).attack == 0.5375, close);
    BOOST_TEST(attack(200, 0).attack_most == 0.0, close);
    BOOST_TEST(attack(200, 3).attack == 0.09, close);
    BOOST_TEST(attack(200, 3).attack_most == 0.21, close);
    BOOST_TEST(attack(200, 200).attack_most == 0.35, close);
}

BOOST_AUTO_TEST_CASE(the_client_of_3_3_5a_has_its_own)
{
    PowerShares shares;
    auto spell = spell_of(100);
    spell.effect_bonus_coefficient = {0.25F, 0.5F, 1.0F};
    BOOST_TEST((power_share(Expansion::wotlk, shares, spell, 0) == PowerShare{0.25, 0, 0})); // with no table too
    shares.set(100, 0, {.attack = 0.1});
    shares.set(100, 1, {.spell = 0.75});
    BOOST_TEST((power_share(Expansion::wotlk, shares, spell, 0) == PowerShare{0.25, 0.1, 0.1}));
    BOOST_TEST((power_share(Expansion::wotlk, shares, spell, 1) == PowerShare{0.75, 0, 0})); // the table's instead
    BOOST_TEST((power_share(Expansion::wotlk, shares, spell, 2) == PowerShare{1, 0, 0}));
    BOOST_TEST((power_share(Expansion::tbc, shares, spell, 2) == PowerShare{})); // another client's says nothing
    // One that goes by the rules of a weapon: 1 is what those that have none say; a hammer of light has its own.
    spell.defense_type = 3;
    BOOST_TEST(power_share(Expansion::wotlk, spell, 0).value() == 0.25);
    BOOST_TEST(!power_share(Expansion::wotlk, spell, 2).has_value());
    spell.school_mask = physical;
    BOOST_TEST(!power_share(Expansion::wotlk, spell, 0).has_value());
    BOOST_TEST((power_share(Expansion::wotlk, shares, spell, 0) == PowerShare{0, 0.1, 0.1}));
}

BOOST_AUTO_TEST_CASE(whose_attack_power)
{
    auto spell = spell_of(100);
    BOOST_TEST(!of_ranged_power(spell));
    spell.spell_class_set = 9; // a trap, then a shot, then a bite
    BOOST_TEST(of_ranged_power(spell));
    spell.defense_type = 3;
    BOOST_TEST(of_ranged_power(spell));
    spell.defense_type = 2;
    BOOST_TEST(!of_ranged_power(spell));
    spell.spell_class_set = 8;
    spell.defense_type = 3; // thrown by a rogue
    BOOST_TEST(!of_ranged_power(spell));
}

BOOST_AUTO_TEST_SUITE_END()
