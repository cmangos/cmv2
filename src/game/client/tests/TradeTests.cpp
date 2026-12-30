// SPDX-License-Identifier: MIT
// The trade (packets/Trade.h): the official servers' to the byte (3.3.5a), what differs by version, what would write in the clients' memory.
#include "game/client/packets/Trade.h"
#include "game/client/testing/ScopedVersion.h"

#include <boost/test/unit_test.hpp>

#include <vector>

using namespace cm::client;
using cm::link::Expansion;
using testing::ScopedVersion;
using Bytes = std::vector<std::uint8_t>;

BOOST_AUTO_TEST_SUITE(trade_packets)

BOOST_AUTO_TEST_CASE(an_offer_as_the_official_servers_told_it)
{
    ScopedVersion const version{Expansion::wotlk};
    // 15 of an item its player conjured, in the first place.
    Bytes const told{1, 0x19, 2, 0, 0, 3, 0, 0, 0, 3, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x8e, 0x1f, 0, 0, 0xa0, 0x46, 0, 0, 0x0f, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff, 0xff, 0xff, 0x40, 0x5a, 0x37,
        0x21, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    TradeOffer offer{.others = true, .trade = 0x219, .changes = 3, .version = 3};
    offer.items.push_back({.slot = 0, .entry = 8078, .display = 18080, .count = 15, .charges = 0xFFFFFFFF, .suffix = 0x21375a40});
    BOOST_TEST(write_trade_offer(offer).value() == told, boost::test_tools::per_element());
    BOOST_TEST((read_trade_offer(told).value() == offer));
    // The bag of the other is full.
    BOOST_TEST(write_trade_closed(4, false) == (Bytes{12, 0, 0, 0, 4, 0, 0, 0, 0, 0, 0, 0, 0}), boost::test_tools::per_element());
    BOOST_TEST(write_trade_closed(4, true).at(8) == 1);
    BOOST_TEST(write_trade_closed(17, true).at(8) == 0);
    BOOST_TEST(write_trade_closed(17, false).at(8) == 1);
    BOOST_TEST(write_trade_open(0xd1) == (Bytes{2, 0, 0, 0, 0xd1, 0, 0, 0}), boost::test_tools::per_element());
    BOOST_TEST(write_trade_begin(0x0280000200d9e5) == (Bytes{1, 0, 0, 0, 0xe5, 0xd9, 0, 2, 0, 0x80, 2, 0}), boost::test_tools::per_element());
    BOOST_TEST(write_trade_status(TradeStatus::complete) == (Bytes{8, 0, 0, 0}), boost::test_tools::per_element());
    auto const set = read_set_trade_item(Bytes{0, 0x15, 3}).value();
    BOOST_TEST(set.slot == 0);
    BOOST_TEST((set.from == InventoryPlace{0x15, 3}));
    BOOST_TEST(read_accept_trade(Bytes{3, 0, 0, 0}).value() == 3U);
}

BOOST_AUTO_TEST_CASE(what_each_version_has)
{
    for (auto const expansion : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
    {
        ScopedVersion const version{expansion};
        bool const has_more = expansion != Expansion::classic;
        TradeOffer offer{.others = true, .trade = has_more ? 7U : 0U, .changes = 4, .version = 5, .money = 6, .spell = 8};
        for (std::uint8_t slot = 0; slot < trade_slots; ++slot)
            offer.items.push_back({.slot = slot, .entry = 25U + slot, .display = 1, .count = 2, .wrapped = slot == 3, .wrapped_by = 9, .enchantment = 10,
                .gems = has_more ? std::array{11U, 12U, 13U} : std::array{0U, 0U, 0U}, .made_by = 14, .charges = 15, .suffix = 16, .random_property = 17,
                .lock = 18, .max_durability = 20, .durability = 19});
        auto const body = write_trade_offer(offer).value();
        BOOST_TEST(body.size() == (has_more ? 21U + (7 * 73) : 17U + (7 * 61)));
        BOOST_TEST((read_trade_offer(body).value() == offer));
        BOOST_TEST(!read_trade_offer(std::span{body}.first(body.size() - 1)));
        BOOST_TEST(write_trade_open(7).size() == (has_more ? 8U : 4U));
    }
}

BOOST_AUTO_TEST_CASE(what_would_make_a_client_fall_is_not_written)
{
    ScopedVersion const version{Expansion::tbc};
    TradeOffer offer;
    offer.items.push_back({.slot = trade_slots});
    BOOST_TEST(!write_trade_offer(offer));
    offer.items = {{.slot = 1}, {.slot = 1}};
    BOOST_TEST(!write_trade_offer(offer));
}

BOOST_AUTO_TEST_CASE(what_is_not_its_size)
{
    BOOST_TEST(!read_set_trade_item(Bytes{0, 1}));
    BOOST_TEST(!read_set_trade_item(Bytes{0, 1, 2, 3}));
    BOOST_TEST(!read_clear_trade_item(Bytes{}));
    BOOST_TEST(!read_set_trade_gold(Bytes{0, 1, 2}));
    BOOST_TEST(!read_accept_trade(Bytes{0, 1, 2, 3, 4}));
}

BOOST_AUTO_TEST_SUITE_END()
