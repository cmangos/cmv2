// SPDX-License-Identifier: MIT
// Buying, selling, the repairs (packets/Vendor.h): the official servers' and their clients', to the byte (2.4.1, 3.0.3,
// 3.2.2a), what differs by version, and what is cut short or too long.
#include "game/client/packets/Vendor.h"
#include "game/client/testing/ScopedVersion.h"

#include <boost/test/unit_test.hpp>

#include <vector>

using namespace cm::client;
using cm::link::Expansion;
using testing::ScopedVersion;
using Bytes = std::vector<std::uint8_t>;

BOOST_AUTO_TEST_SUITE(vendor_packets)

BOOST_AUTO_TEST_CASE(a_purchase_as_the_official_servers_told_it)
{
    ScopedVersion const version{Expansion::tbc};
    // A lot of 200 arrows, on a stack and a new one.
    constexpr std::uint64_t npc = 0xf1300005110001c0;
    auto const asked =
        read_buy(Bytes{0xc0, 0x01, 0, 0x11, 0x05, 0, 0x30, 0xf1, 0x14, 0x2c, 0, 0, 0x01, 0x01}).value();
    BOOST_TEST(asked.npc == npc);
    BOOST_TEST(asked.item == 0x2c14U);
    BOOST_TEST(asked.lots == 1U);
    BOOST_TEST(write_bought(npc, 20, no_limit, 200) ==
                   (Bytes{0xc0, 0x01, 0, 0x11, 0x05, 0, 0x30, 0xf1, 0x14, 0, 0, 0, 0xff, 0xff, 0xff, 0xff, 0xc8, 0, 0, 0}),
               boost::test_tools::per_element());
    ItemPush push;
    push.player = 0x2e0813;
    push.from_npc = true;
    push.place = {0x16, 0};
    push.item = 0x2c14;
    push.count = 0x71;
    push.total = 0x43f;
    BOOST_TEST(write_item_push(push) ==
                   (Bytes{0x13, 0x08, 0x2e, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0x16, 0, 0,
                          0,    0,    0x14, 0x2c, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x71, 0, 0, 0, 0x3f, 0x04, 0, 0}),
               boost::test_tools::per_element());
    // Sold.
    auto const sale = read_sell(Bytes{0x7a, 0x19, 0, 0x48, 0x3b, 0, 0x30, 0xf1, 0xbb, 0x7c, 0x94, 0x5f, 0, 0, 0, 0x40, 0}).value();
    BOOST_TEST(sale.item == 0x400000005f947cbbU);
    BOOST_TEST(sale.count == 0U);
    BOOST_TEST(write_sold(sale.npc, sale.item, SellResult::sold) ==
                   (Bytes{0x7a, 0x19, 0, 0x48, 0x3b, 0, 0x30, 0xf1, 0xbb, 0x7c, 0x94, 0x5f, 0, 0, 0, 0x40, 0}),
               boost::test_tools::per_element());
    // All of it.
    auto const repair = read_repair(Bytes{0xc0, 0x01, 0, 0x11, 0x05, 0, 0x30, 0xf1, 0, 0, 0, 0, 0, 0, 0, 0, 0}).value();
    BOOST_TEST(repair.item == 0U);
    BOOST_TEST(!repair.from_guild);
}

BOOST_AUTO_TEST_CASE(what_3_3_5a_says_otherwise)
{
    ScopedVersion const version{Expansion::wotlk};
    // 10 lots of the article 128.
    auto const asked = read_buy(Bytes{0x7c, 0x27, 0, 0xac, 0x84, 0, 0x30, 0xf1, 0x31, 0x9f, 0, 0, 0x80, 0, 0, 0,
                                      0x0a, 0,    0, 0,    1}).value();
    BOOST_TEST(asked.number == 128U);
    BOOST_TEST(asked.lots == 10U);
    BOOST_TEST(read_buyback(Bytes{0x85, 0x22, 0, 0xf8, 0x3f, 0, 0x30, 0xf1, 0x52, 0, 0, 0}).value().slot == 82U);
}

BOOST_AUTO_TEST_CASE(a_list_and_the_sizes)
{
    for (auto const expansion : testing::all_versions)
        BOOST_TEST_CONTEXT(cm::link::to_string(expansion))
        {
            ScopedVersion const version{expansion};
            bool const costs = expansion != Expansion::classic;
            std::vector<VendorRow> rows{{1, 25, 1542, no_limit, 36, 20, 1, 0}, {7, 26, 3, 2, 10, 0, 5, costs ? 9U : 0U}};
            auto const body = write_vendor_list(9, rows);
            BOOST_TEST(body.size() == 9U + 2U * (costs ? 32U : 28U));
            BOOST_TEST((read_vendor_list(body).value() == rows));
            BOOST_TEST(body[9 + (costs ? 32 : 28) + 20] == 0xFFU); // none: -1
            BOOST_TEST(write_vendor_list(9, {}).size() == 10U);
            rows.resize(200);
            // 1.12.1's client holds 128: the others would go over the spells it knows.
            BOOST_TEST(read_vendor_list(write_vendor_list(9, rows)).value().size() ==
                       (expansion == Expansion::classic ? 128U : 150U));

            bool const later = expansion == Expansion::wotlk;
            for (std::size_t size = 0; size < 34; ++size)
            {
                Bytes const any(size, 1);
                BOOST_TEST(read_buy(any).has_value() == (size == (later ? 21U : 14U)), size);
                BOOST_TEST(read_buy_in_slot(any).has_value() == (size == (later ? 29U : 22U)), size);
                BOOST_TEST(read_sell(any).has_value() == (size == (later ? 20U : 17U)), size);
                BOOST_TEST(read_buyback(any).has_value() == (size == 12U), size);
                BOOST_TEST(read_repair(any).has_value() == (size == (costs ? 17U : 16U)), size);
            }
            BOOST_TEST(write_item_push({}).size() == (costs ? 45U : 41U));
        }
}

BOOST_AUTO_TEST_SUITE_END()
