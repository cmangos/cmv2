// SPDX-License-Identifier: MIT
// Auras taken away, stolen, that stayed; and what an immunity stopped: official packets read, and written again byte for byte.
#include "Bytes.h"

#include "game/client/packets/Dispels.h"
#include "game/client/testing/ScopedVersion.h"

#include <boost/test/unit_test.hpp>

#include <vector>

using namespace cm::client;
using cm::client::testing::all_versions;
using cm::client::testing::from_hex;
using cm::client::testing::same_bytes;
using cm::client::testing::ScopedVersion;

BOOST_AUTO_TEST_SUITE(client_dispels)

BOOST_AUTO_TEST_CASE(taken_away)
{
    {
        ScopedVersion const version{Expansion::classic};
        auto const one = same_bytes("010601050100""0000f0060000", read_dispelled, write_dispelled); // no official one: as its client reads it
        BOOST_TEST((one.auras == std::vector<Dispelled::One>{{1776, false}}));
        BOOST_TEST(one.spell == 0U); // it is not told which spell did it
    }
    {
        ScopedVersion const version{Expansion::tbc};
        auto const harmed = same_bytes("0f522c36010f522c36017b130000000100000019b1000001", read_dispelled, write_dispelled);
        BOOST_TEST(harmed.spell == 4987U);
        BOOST_TEST(harmed.target == harmed.caster);
        BOOST_TEST((harmed.auras == std::vector<Dispelled::One>{{45337, true}}));
    }
    ScopedVersion const version{Expansion::wotlk};
    auto const two = same_bytes("8f901ec101068ff3a37802064c1f0000000200000056bd00000026bf000000", read_dispelled, write_dispelled);
    BOOST_TEST(two.spell == 8012U);
    BOOST_TEST((two.auras == std::vector<Dispelled::One>{{48470, false}, {48934, false}}));
    auto const stolen = same_bytes("8fdf196101068f4e18290306f1760000000100000056bd000000", read_dispelled, write_dispelled);
    BOOST_TEST(stolen.spell == 30449U);
    // None: 1.12.1's client would read one all the same.
    BOOST_TEST(!read_dispelled(from_hex("01050106" "4c1f0000" "00" "00000000")));
}

BOOST_AUTO_TEST_CASE(those_that_stay)
{
    ScopedVersion const version{Expansion::wotlk};
    // Not same_bytes: it goes on to its end, and cut after an aura it is another one.
    auto const official = from_hex("f3a3780200000006901ec101000000064c1f000014040000b4640000");
    auto const two = read_not_dispelled(official);
    BOOST_TEST_REQUIRE(two.has_value());
    BOOST_TEST(two->spell == 8012U);
    BOOST_TEST((two->auras == std::vector<std::uint32_t>{1044, 25780}));
    BOOST_TEST(write_not_dispelled(*two) == official, boost::test_tools::per_element());
    for (auto const expansion : all_versions)
    {
        ScopedVersion const one_of{expansion};
        auto const body = write_not_dispelled({.caster = 1, .target = 2, .spell = 988, .auras = {10, 20, 30}});
        // Sixteen bytes and four each in 1.12.1, or its client never comes out of it.
        BOOST_TEST(body.size() == (expansion == Expansion::classic ? 28U : 32U));
        BOOST_TEST((read_not_dispelled(body).value().auras == std::vector<std::uint32_t>{10, 20, 30}));
        BOOST_TEST(!read_not_dispelled(std::span{body}.first(body.size() - 1)));
    }
}

BOOST_AUTO_TEST_CASE(immune)
{
    for (auto const expansion : all_versions)
    {
        ScopedVersion const version{expansion};
        auto const tick = same_bytes("bfeafb020000000641f0f302000000061bd3000000", read_immune, write_immune);
        BOOST_TEST(tick.spell == 54043U);
        BOOST_TEST(!tick.tick);
        BOOST_TEST(write_immune({.caster = 1, .target = 2, .spell = 3, .tick = true}).back() == 1);
        BOOST_TEST(!read_immune(from_hex("bfeafb020000000641f0f302000000061bd3000002")));
    }
}

BOOST_AUTO_TEST_SUITE_END()
