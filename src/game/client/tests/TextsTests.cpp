// SPDX-License-Identifier: MIT
// The texts within what each client holds: past it, the client would lose the rest of the packet.
#include "game/client/packets/Gossip.h"
#include "game/client/packets/Items.h"
#include "game/client/packets/Objects.h"
#include "game/client/packets/Queries.h"
#include "game/client/packets/Texts.h"
#include "game/client/testing/ScopedVersion.h"
#include "game/client/tests/Bytes.h"

#include <boost/test/unit_test.hpp>

#include <array>
#include <string>
#include <vector>

using namespace cm::client;
using testing::from_hex;
using testing::ScopedVersion;

BOOST_AUTO_TEST_SUITE(texts)

BOOST_AUTO_TEST_CASE(a_text_is_cut_between_two_characters)
{
    static_assert(fit("abc", 3) == "abc");
    static_assert(fit("abcd", 3) == "abc");
    static_assert(fit("abcd", 0).empty());
    std::string const accents = "a\xC3\xA9\xE2\x82\xAC"; // 1, 2 and 3 bytes
    BOOST_TEST(fit(accents, 6) == accents);
    BOOST_TEST(fit(accents, 5) == accents.substr(0, 3));
    BOOST_TEST(fit(accents, 3) == accents.substr(0, 3));
    BOOST_TEST(fit(accents, 2) == "a");
    BOOST_TEST(first_string(std::string_view{"a\0b", 3}) == "a");
}

BOOST_AUTO_TEST_CASE(what_each_version_holds)
{
    std::string const text(10000, 'x');
    for (auto const version : testing::all_versions)
        BOOST_TEST_CONTEXT(cm::link::to_string(version))
        {
            ScopedVersion const scope{version};
            bool const classic = version == Expansion::classic;
            std::size_t const name = classic ? 255 : 1023;

            CreatureAnswer creature;
            creature.entry = 1;
            creature.name = creature.subname = creature.icon = text;
            creature.rank = 3;
            auto const told = read_creature_query_response(write_creature_query_response(creature).value());
            BOOST_TEST_REQUIRE(told.has_value());
            BOOST_TEST(told->name.size() == name);
            BOOST_TEST(told->subname.size() == name);
            BOOST_TEST(told->icon.size() == (classic ? 0U : name));
            BOOST_TEST(told->rank == 3U); // what follows is not lost

            ObjectAnswer object;
            object.entry = 1;
            object.name = object.icon = object.opening = object.closing = text;
            object.fields[23] = 9;
            auto const seen = read_object_query_response(write_object_query_response(object).value());
            BOOST_TEST_REQUIRE(seen.has_value());
            BOOST_TEST(seen->name.size() == name);
            BOOST_TEST(seen->icon.size() == name);
            BOOST_TEST(seen->opening.size() == (classic ? 0U : name));
            BOOST_TEST(seen->closing.size() == (classic ? 0U : name));
            BOOST_TEST(seen->fields[23] == 9U);

            BOOST_TEST(read_page(write_page(1, text, 2)).value().text.size() == (classic ? 1023U : 3999U));

            std::size_t const item = classic ? 255 : 399;
            BOOST_TEST(write_item_name(5, text, 8).size() == 4 + item + 1 + (classic ? 0 : 4));
            ItemCard card;
            card.numbers.stats_count = 10;
            auto const empty = write_item_card(card).size();
            card.name = text;
            BOOST_TEST(write_item_card(card).size() == empty + item * (classic ? 4 : 1));
            card.name = {};
            card.description = text;
            BOOST_TEST(write_item_card(card).size() == empty + 1023U);

            std::array<NpcTextVariant, 8> variants{};
            auto const nothing = write_npc_text(1, variants).size();
            variants[3].male = variants[7].female = text;
            BOOST_TEST(write_npc_text(1, variants).size() ==
                       nothing + 2U * (version == Expansion::wotlk ? 2999U : 1023U));
            PointOfInterest poi;
            poi.name = text;
            BOOST_TEST(write_gossip_poi(poi).size() == 20U + 63U + 1U);
        }
}

// The name of an item another wears: its type since 2.4.3; one that is not is said too.
BOOST_AUTO_TEST_CASE(the_name_of_an_item_in_each_version)
{
    for (auto const version : testing::all_versions)
        BOOST_TEST_CONTEXT(cm::link::to_string(version))
        {
            ScopedVersion const scope{version};
            BOOST_TEST(write_item_name(0x6437, "Ab", 8) ==
                           from_hex(version == Expansion::classic ? "37640000416200" : "3764000041620008000000"),
                       boost::test_tools::per_element());
            BOOST_TEST(write_no_item(0x6437) == from_hex("37640080"), boost::test_tools::per_element());
        }
}

// The options of a menu: past what the window holds, the client reads the rest out of step.
BOOST_AUTO_TEST_CASE(a_menu_has_no_more_options_than_its_window)
{
    for (auto const version : testing::all_versions)
        BOOST_TEST_CONTEXT(cm::link::to_string(version))
        {
            ScopedVersion const scope{version};
            std::size_t const most = version == Expansion::wotlk ? 32 : 15;
            GossipMenu menu;
            menu.npc = 9;
            menu.text = 5;
            if (version != Expansion::classic)
                menu.menu = 3;
            menu.options.resize(most, GossipOption{1, 2, true, 0, "Yes", {}});
            auto const body = write_gossip_menu(menu);
            BOOST_TEST_REQUIRE(body.has_value());
            BOOST_TEST((read_gossip_menu(*body).value() == menu));
            menu.options.front().text.assign(5000, 'y');
            BOOST_TEST(read_gossip_menu(write_gossip_menu(menu).value()).value().options.front().text.size() == 2047U);
            menu.options.push_back({});
            BOOST_TEST(!write_gossip_menu(menu).has_value());
        }
}

BOOST_AUTO_TEST_SUITE_END()
