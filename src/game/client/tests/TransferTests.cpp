// SPDX-License-Identifier: MIT
// To another map, in every version: the bytes the official servers wrote.
#include "game/client/packets/Transfer.h"
#include "game/client/testing/ScopedVersion.h"
#include "game/client/tests/Bytes.h"

#include <boost/test/unit_test.hpp>

#include <array>

using namespace cm::client;
using testing::ScopedVersion;
using testing::from_hex;
using testing::same_bytes;

BOOST_AUTO_TEST_SUITE(transfer)

BOOST_AUTO_TEST_CASE(to_another_map_as_the_official_servers_said_it)
{
    ScopedVersion const version{Expansion::tbc};
    BOOST_TEST(same_bytes("12020000", read_transfer_pending, [](std::uint32_t map) { return write_transfer_pending(map); }) == 530U);
    auto const outland = same_bytes("120200002c482d46bcfbdcc51da4b8411cf81040", read_new_world, write_new_world);
    BOOST_TEST(outland.map == 530U);
    BOOST_TEST(outland.x == 11090.04296875F);
    BOOST_TEST(outland.y == -7071.466796875F);
    BOOST_TEST(outland.z == 23.08013343811035F);
    BOOST_TEST(outland.orientation == 2.265143394470215F);
    ScopedVersion const later{Expansion::wotlk};
    BOOST_TEST(same_bytes("e6000000e976e443845e0842e02d88c2e5cb9640", read_new_world, write_new_world).map == 230U);
}

// Aboard a ship: its kind and the map it leaves, then a place on it.
BOOST_AUTO_TEST_CASE(by_a_ship_as_the_official_servers_said_it)
{
    ScopedVersion const version{Expansion::wotlk};
    auto const official = from_hex("3b02000048e8020000000000");
    auto const pending = read_transfer(official).value();
    BOOST_TEST(write_transfer_pending(pending.map, pending.by) == official, boost::test_tools::per_element());
    BOOST_TEST((pending.map == 571U && pending.by == ByShip{.ship = 190536, .from = 0}));
    auto const on_it = same_bytes("3b0200004a36b7401cbb9e404c291741b9ab9840", read_new_world, write_new_world);
    BOOST_TEST((on_it.map == 571U && on_it.x == 5.7253771F && on_it.z == 9.4475822F));
    for (auto const* const wrong : {"3b02000048e80200", "3b02000048e802000000000000"})
        BOOST_TEST(!read_transfer(from_hex(wrong)).has_value(), wrong);
    BOOST_TEST(!read_transfer_pending(from_hex("3b02000048e8020000000000")).has_value());
}

BOOST_AUTO_TEST_CASE(why_it_does_not_go_there)
{
    constexpr std::array all{TransferAborted::full, TransferAborted::not_found, TransferAborted::too_many_instances, TransferAborted::in_combat};
    for (auto const expansion : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
    {
        ScopedVersion const version{expansion};
        for (auto const why : all)
            BOOST_TEST((read_transfer_aborted(write_transfer_aborted(631, why)) == why));
        BOOST_TEST(!read_transfer_aborted({}).has_value());
        BOOST_TEST(!read_transfer_aborted(std::array<std::uint8_t, 7>{}).has_value());
    }
    // 1.12.1's reads nothing but the reason, and would take the map for it.
    ScopedVersion const classic{Expansion::classic};
    BOOST_TEST(write_transfer_aborted(34, TransferAborted::not_found) == from_hex("02"), boost::test_tools::per_element());
    ScopedVersion const tbc{Expansion::tbc};
    BOOST_TEST(write_transfer_aborted(34, TransferAborted::not_found) == from_hex("2200000002"), boost::test_tools::per_element());
    ScopedVersion const wotlk{Expansion::wotlk}; // numbered one more, and the byte behind that the official ones always have: 04 00, 06 00
    BOOST_TEST(write_transfer_aborted(34, TransferAborted::not_found) == from_hex("220000000300"), boost::test_tools::per_element());
    BOOST_TEST(write_transfer_aborted(34, TransferAborted::too_many_instances) == from_hex("220000000400"), boost::test_tools::per_element());
    BOOST_TEST(write_transfer_aborted(34, TransferAborted::in_combat) == from_hex("220000000600"), boost::test_tools::per_element());
}

BOOST_AUTO_TEST_SUITE_END()
