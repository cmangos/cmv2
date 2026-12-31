// SPDX-License-Identifier: MIT
// The masters of the taxis, in every version, byte for byte as the official servers and their clients wrote them (2.3.3, 3.3.5a; of 1.12.1 none is
// known: as its client reads and writes them).
#include "game/client/packets/Taxi.h"
#include "game/client/testing/ScopedVersion.h"
#include "game/client/tests/Bytes.h"

#include <boost/test/unit_test.hpp>

#include <cstdint>
#include <string>
#include <vector>

using namespace cm::client;
using testing::ScopedVersion;
using testing::same_bytes;
using Bytes = std::vector<std::uint8_t>;

BOOST_AUTO_TEST_SUITE(taxi)

BOOST_AUTO_TEST_CASE(the_map_of_the_flights)
{
    {
        ScopedVersion const version{Expansion::tbc};
        auto const map = same_bytes("0100000073500000fe0e0cf01b000000faa804ce5115098047c300201800509b010c3088280000000400000000000000", read_taxi_map, write_taxi_map);
        BOOST_TEST(map.master == 0xF00C'0EFE'0000'5073U);
        BOOST_TEST(map.node == 27U);
        BOOST_TEST((map.known.has(2) && map.known.has(26) && map.known.has(27) && map.known.has(100) && map.known.has(129)));
        BOOST_TEST((!map.known.has(1) && !map.known.has(3) && !map.known.has(213)));
    }
    {
        ScopedVersion const version{Expansion::wotlk};
        auto const map = same_bytes("01000000391a00b85c0030f1b7000000f20804c650040100408200001800008001001000000044000400100002001000000000006100000000000000000000000000000000000000",
            read_taxi_map, write_taxi_map);
        BOOST_TEST(map.node == 183U);
        BOOST_TEST((map.known.has(183) && map.known.has(100) && map.known.has(129) && map.known.has(213) && !map.known.has(214)));
    }
    TaxiMap map;
    map.master = 0x0102;
    map.node = 2;
    for (auto const node : {0U, 1U, 32U, 33U, 256U, 257U, 448U, 449U, 0xFFFF'FFFFU})
        map.known.add(node);
    BOOST_TEST(map.known.count() == 6U);
    BOOST_TEST((!map.known.has(0) && !map.known.has(449) && !map.known.has(0xFFFF'FFFFU)));
    for (auto const expansion : testing::all_versions)
    {
        ScopedVersion const version{expansion};
        auto const bytes = write_taxi_map(map);
        BOOST_TEST(bytes.size() == (expansion == Expansion::wotlk ? 72U : 48U));
        BOOST_TEST((bytes[16] == 0x01 && bytes[19] == 0x80 && bytes[20] == 0x01)); // 1, 32, 33
        auto const back = read_taxi_map(bytes).value();
        BOOST_TEST(back.known.has(256));
        BOOST_TEST(back.known.has(448) == (expansion == Expansion::wotlk));
    }
}

BOOST_AUTO_TEST_CASE(what_is_asked_of_a_master)
{
    for (auto const expansion : testing::all_versions)
    {
        ScopedVersion const version{expansion};
        auto const status = same_bytes("391a00b85c0030f101", read_taxi_status, write_taxi_status);
        BOOST_TEST((status.known && status.master == 0xF130'005C'B800'1A39U));
        BOOST_TEST(write_taxi_status({.master = 5, .known = false}).back() == 0);
        BOOST_TEST(read_taxi_master(testing::from_hex("53160002700030f1")).value() == 0xF130'0070'0200'1653U);
        BOOST_TEST(!read_taxi_master(testing::from_hex("53160002700030")).has_value());
        BOOST_TEST(!read_taxi_master(testing::from_hex("53160002700030f100")).has_value());
        auto const direct = same_bytes("07160000fc4901f08000000075000000", read_activate_taxi, write_activate_taxi);
        BOOST_TEST((direct.nodes == std::vector<std::uint32_t>{128, 117} && !direct.said_price));
        for (std::uint8_t code = 0; code <= 12; ++code)
        {
            auto const bytes = write_taxi_reply(static_cast<TaxiReply>(code));
            BOOST_TEST((bytes == Bytes{code, 0, 0, 0}));
            BOOST_TEST((read_taxi_reply(bytes).value() == static_cast<TaxiReply>(code)));
        }
        BOOST_TEST(!read_taxi_reply(Bytes{13, 0, 0, 0}).has_value());
        BOOST_TEST(static_cast<int>(TaxiReply::busy) == 7);
        BOOST_TEST(static_cast<int>(TaxiReply::same_node) == 11);
    }
}

BOOST_AUTO_TEST_CASE(a_flight_by_other_nodes)
{
    for (auto const expansion : {Expansion::classic, Expansion::tbc})
    {
        ScopedVersion const version{expansion};
        auto const request = same_bytes("73500000fe0e0cf0da020000030000001b0000001a00000040000000", read_activate_taxi_express, write_activate_taxi_express);
        BOOST_TEST((request.nodes == std::vector<std::uint32_t>{27, 26, 64} && request.said_price == 730U));
    }
    ScopedVersion const version{Expansion::wotlk};
    auto const request = same_bytes("441b0060010030f103000000020000000600000007000000", read_activate_taxi_express, write_activate_taxi_express);
    BOOST_TEST((request.nodes == std::vector<std::uint32_t>{2, 6, 7} && !request.said_price));
    // Fewer than two, or more than it has, or than there are.
    BOOST_TEST(!read_activate_taxi_express(testing::from_hex("441b0060010030f10100000002000000")).has_value());
    BOOST_TEST(!read_activate_taxi_express(testing::from_hex("441b0060010030f10300000002000000")).has_value());
    BOOST_TEST(!read_activate_taxi_express(testing::from_hex("441b0060010030f1ffffffff02000000")).has_value());
    TaxiRequest many;
    many.nodes.assign(most_taxi_nodes, 1);
    BOOST_TEST(read_activate_taxi_express(write_activate_taxi_express(many)).has_value());
    many.nodes.push_back(1);
    BOOST_TEST(!read_activate_taxi_express(write_activate_taxi_express(many)).has_value());
}

BOOST_AUTO_TEST_SUITE_END()
