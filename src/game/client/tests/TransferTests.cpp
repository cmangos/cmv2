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
    BOOST_TEST(same_bytes("12020000", read_transfer_pending, write_transfer_pending) == 530U);
    auto const outland = same_bytes("120200002c482d46bcfbdcc51da4b8411cf81040", read_new_world, write_new_world);
    BOOST_TEST(outland.map == 530U);
    BOOST_TEST(outland.x == 11090.04296875F);
    BOOST_TEST(outland.y == -7071.466796875F);
    BOOST_TEST(outland.z == 23.08013343811035F);
    BOOST_TEST(outland.orientation == 2.265143394470215F);
    ScopedVersion const later{Expansion::wotlk};
    BOOST_TEST(same_bytes("e6000000e976e443845e0842e02d88c2e5cb9640", read_new_world, write_new_world).map == 230U);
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
