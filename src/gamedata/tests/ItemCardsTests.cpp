// SPDX-License-Identifier: MIT
#include "gamedata/ItemCards.h"

#include <boost/test/unit_test.hpp>

#include <string>

using namespace cm;
using gamedata::ItemCards;

BOOST_AUTO_TEST_SUITE(cards_of_items)

BOOST_AUTO_TEST_CASE(a_card_has_what_its_line_says)
{
    auto const cards = ItemCards::parse("# a remark\r\n"
                                        "\n"
                                        "6948\tHearthstone\tReturns you to a place. #1\titem_class=15 bonding=1 spell_1=8690 spell_cooldown_ms_1=0\r\n"
                                        "25\tWorn Shortsword\t\titem_class=2  item_subclass=7 damage_min_1=1.5 damage_max_1=3 damage_school_5=6 class_mask=-1 race_mask=1101 "
                                        "stat_type_10=7 stat_value_10=-3 spell_category_cooldown_ms_5=12 socket_3=8 armor_damage_modifier=-2e1 holiday=5 buy_count=4\n"
                                        "7\t\t\t");
    BOOST_REQUIRE_MESSAGE(cards, cards.error());
    BOOST_TEST(cards->size() == 3U);
    BOOST_TEST(!cards->find(26));
    BOOST_TEST(!cards->find(0));
    auto const sword = cards->find(25).value();
    BOOST_TEST(sword.entry == 25U);
    BOOST_TEST(sword.name == "Worn Shortsword");
    BOOST_TEST(sword.description.empty());
    auto const& n = sword.numbers;
    BOOST_TEST(n.item_class == 2U);
    BOOST_TEST(n.item_subclass == 7U);
    BOOST_TEST(n.damages[0].min == 1.5F);
    BOOST_TEST(n.damages[0].max == 3.F);
    BOOST_TEST(n.damages[4].school == 6U);
    BOOST_TEST(n.class_mask == -1);
    BOOST_TEST(n.race_mask == 1101);
    BOOST_TEST(n.stats[9].type == 7);
    BOOST_TEST(n.stats[9].value == -3);
    BOOST_TEST(n.stats[8].type == -1); // not said: as it is in ItemNumbers
    BOOST_TEST(n.spells[4].category_cooldown_ms == 12);
    BOOST_TEST(n.spells[0].cooldown_ms == -1);
    BOOST_TEST(n.sockets[2] == 8U);
    BOOST_TEST(n.armor_damage_modifier == -20.F);
    BOOST_TEST(n.holiday == 5U); // the last one
    BOOST_TEST(sword.buy_count == 4U);
    auto const stone = cards->find(6948).value();
    BOOST_TEST(stone.description == "Returns you to a place. #1");
    BOOST_TEST(stone.numbers.spells[0].cooldown_ms == 0);
    BOOST_TEST(stone.buy_count == 1U);
    BOOST_TEST(cards->find(7).value().name.empty());
}

BOOST_AUTO_TEST_CASE(what_makes_no_sense_is_refused)
{
    for (auto const& [text, why] : {std::pair{"25 Sword", "line 1"}, std::pair{"0\tx\t\t", "line 1"}, std::pair{"2147483648\tx\t\t", "line 1"},
             std::pair{"25\tx\t\t\n25\ty\t\t", "25"}, std::pair{"1\tx\t\t\n2\tx\t\tsharpness=3", "sharpness"}, std::pair{"1\tx\t\titem_class=-1", "item_class"},
             std::pair{"1\tx\t\titem_class=", "item_class"}, std::pair{"1\tx\t\tstat_type_11=1", "stat_type_11"}, std::pair{"1\tx\t\tdamage_min_1=nan", "damage_min_1"},
             std::pair{"1\tx\t\tdamage_min_1=1,5", "damage_min_1"}, std::pair{"1\tx\t\tarmor=1.5", "armor"}, std::pair{"1\tx\t\tarmor=1\tblock=1", "line 1"},
             std::pair{"1\tx\t\tbuy_count=many", "many"}})
    {
        auto const cards = ItemCards::parse(text);
        BOOST_REQUIRE_MESSAGE(!cards, text);
        BOOST_TEST(cards.error().contains(why), cards.error());
    }
    BOOST_TEST(!ItemCards::read("no/such/file.txt"));
}

BOOST_AUTO_TEST_SUITE_END()
