// SPDX-License-Identifier: MIT
// The packets a player moves its items with (packets/Inventory.h): the official servers' and their clients', to the byte
// (2.4.1; 3.0.3 to 3.2.2a), what differs by version, and what is cut short or too long.
#include "game/client/packets/Inventory.h"
#include "game/client/testing/ScopedVersion.h"

#include <boost/test/unit_test.hpp>

#include <initializer_list>
#include <vector>

using namespace cm::client;
using cm::link::Expansion;
using testing::ScopedVersion;
using Bytes = std::vector<std::uint8_t>;

BOOST_AUTO_TEST_SUITE(inventory_packets)

BOOST_AUTO_TEST_CASE(the_requests_as_the_clients_sent_them)
{
    {
        ScopedVersion const version{Expansion::tbc};
        // The second: 31 was emptied into 27.
        BOOST_TEST((read_swap_item(Bytes{0x15, 0x0c, 0xff, 0x0c}).value() == ItemMove{{255, 12}, {21, 12}}));
        BOOST_TEST((read_swap_inv_item(Bytes{0x1f, 0x1b}).value() == ItemMove{{255, 31}, {255, 27}}));
        BOOST_TEST((read_item_place(Bytes{0x15, 0x0c}).value() == InventoryPlace{21, 12}));
        // One of a stack of the bank, in a bag.
        auto const split = read_split_item(Bytes{0x43, 0x07, 0x15, 0x0c, 0x01}).value();
        BOOST_TEST((split.move == ItemMove{{67, 7}, {21, 12}}));
        BOOST_TEST(split.count == 1U);
        auto const destroyed = read_destroy_item(Bytes{0xff, 0x1d, 0, 0, 0, 0}).value();
        BOOST_TEST((destroyed.move.from == InventoryPlace{255, 29}));
        BOOST_TEST(destroyed.count == 0U);
        BOOST_TEST(read_set_ammo(Bytes{0x9c, 0x6d, 0, 0}).value() == 28060U);
    }
    ScopedVersion const version{Expansion::wotlk};
    // The helm (0) to the backpack (37).
    BOOST_TEST((read_swap_inv_item(Bytes{0x25, 0x00}).value() == ItemMove{{255, 0}, {255, 37}}));
    auto const split = read_split_item(Bytes{0x13, 0x06, 0x14, 0x0e, 0x0a, 0, 0, 0}).value();
    BOOST_TEST((split.move == ItemMove{{19, 6}, {20, 14}}));
    BOOST_TEST(split.count == 10U);
    BOOST_TEST(read_destroy_item(Bytes{0x13, 0x0c, 1, 2, 0, 0}).value().count == 0x201U);
    BOOST_TEST((read_autostore_bag_item(Bytes{0x15, 0x03, 0x43}).value() == ItemMove{{21, 3}, {67, 255}}));
}

BOOST_AUTO_TEST_CASE(a_request_of_another_size_is_refused)
{
    for (auto const expansion : testing::all_versions)
    {
        ScopedVersion const version{expansion};
        std::size_t const split = expansion == Expansion::wotlk ? 8 : 5;
        for (std::size_t size = 0; size < 12; ++size)
            BOOST_TEST_CONTEXT(cm::link::to_string(expansion) << ", " << size)
            {
                Bytes const body(size, 1);
                BOOST_TEST(read_swap_item(body).has_value() == (size == 4));
                BOOST_TEST(read_swap_inv_item(body).has_value() == (size == 2));
                BOOST_TEST(read_item_place(body).has_value() == (size == 2));
                BOOST_TEST(read_autoequip_item_slot(body).has_value() == (size == 9));
                BOOST_TEST(read_autostore_bag_item(body).has_value() == (size == 3));
                BOOST_TEST(read_split_item(body).has_value() == (size == split));
                BOOST_TEST(read_destroy_item(body).has_value() == (size == 6));
                BOOST_TEST(read_set_ammo(body).has_value() == (size == 4));
            }
    }
}

BOOST_AUTO_TEST_CASE(the_answers_as_the_official_servers_sent_them)
{
    {
        ScopedVersion const version{Expansion::tbc};
        // In combat.
        BOOST_TEST(write_inventory_change_failure({60, 0x400000005823b2c2, 0, 0, 0}).value() ==
                       (Bytes{0x3c, 0xc2, 0xb2, 0x23, 0x58, 0, 0, 0, 0x40, 0, 0, 0, 0, 0, 0, 0, 0, 0}),
                   boost::test_tools::per_element());
        BOOST_TEST(write_destroy_object(0x400000011452371f) == (Bytes{0x1f, 0x37, 0x52, 0x14, 0x01, 0, 0, 0x40}),
                   boost::test_tools::per_element());
        BOOST_TEST(write_inventory_change_failure({}).value() == Bytes{0}, boost::test_tools::per_element());
    }
    {
        ScopedVersion const version{Expansion::wotlk};
        // A two-handed weapon on the main hand, the off hand taken.
        BOOST_TEST(write_inventory_change_failure({12, 0x400000008567a6f7, 0x40000000b0894840, 255, 0}).value() ==
                       (Bytes{0x0c, 0xf7, 0xa6, 0x67, 0x85, 0, 0, 0, 0x40, 0x40, 0x48, 0x89, 0xb0, 0, 0, 0, 0x40, 0xff}),
                   boost::test_tools::per_element());
        BOOST_TEST(write_destroy_object(1).size() == 9U);
    }
    // The level an item asks: before the items in 1.12.1, last then.
    for (auto const expansion : testing::all_versions)
    {
        ScopedVersion const version{expansion};
        auto const body = write_inventory_change_failure({1, 2, 3, 4, 60}).value();
        BOOST_TEST_REQUIRE(body.size() == 22U);
        BOOST_TEST(body[expansion == Expansion::classic ? 1 : 18] == 60U);
    }
}

// What some errors add, by version; 3.3.5a's client closes on a category that is 0 or not said.
BOOST_AUTO_TEST_CASE(what_an_error_adds)
{
    for (auto const expansion : testing::all_versions)
        BOOST_TEST_CONTEXT(cm::link::to_string(expansion))
        {
            ScopedVersion const version{expansion};
            bool const wotlk = expansion == Expansion::wotlk;
            for (auto const error : std::initializer_list<std::uint8_t>{84, 85, 89})
            {
                BOOST_TEST(write_inventory_change_failure({error, 2, 3, 4, 0}).has_value() == !wotlk, int{error});
                auto const body = write_inventory_change_failure({error, 2, 3, 4, 0x0102}).value();
                BOOST_TEST_REQUIRE(body.size() == (wotlk ? 22U : 18U), int{error});
                if (wotlk)
                    BOOST_TEST((body[18] == 2U && body[19] == 1U));
            }
            // The level a purchase asks: after the bag, in 3.3.5a alone.
            auto const level = write_inventory_change_failure({87, 2, 3, 4, 60}).value();
            BOOST_TEST_REQUIRE(level.size() == (wotlk ? 22U : 18U));
            if (wotlk)
                BOOST_TEST(level[18] == 60U);
            // Whether to bind what is put on: where it comes from, where it goes.
            auto const bind = write_inventory_change_failure({81, 2, 3, 4, 5, 6, 7}).value();
            if (expansion == Expansion::classic)
                BOOST_TEST(bind.size() == 18U);
            else
                BOOST_TEST(bind == (Bytes{81, 2, 0, 0, 0, 0, 0, 0, 0, 3, 0, 0, 0, 0, 0, 0, 0, 4,
                                          6,  0, 0, 0, 0, 0, 0, 0, 5, 0, 0, 0, 7, 0, 0, 0, 0, 0, 0, 0}),
                           boost::test_tools::per_element());
            // The one that says nothing.
            auto const quiet = quiet_inventory_error();
            BOOST_TEST(quiet.has_value() == (expansion != Expansion::classic));
            if (quiet)
                BOOST_TEST(int{*quiet} == (wotlk ? 83 : 82));
        }
}

BOOST_AUTO_TEST_SUITE_END()
