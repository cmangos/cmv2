// SPDX-License-Identifier: MIT
// The talents and the glyphs, byte for byte: as real clients send them.
#include "game/client/Version.h"
#include "game/client/packets/Talents.h"
#include "game/client/packets/World.h"

#include "Bytes.h"

#include <boost/test/unit_test.hpp>

using namespace cm::client;
using cm::link::Expansion;

BOOST_AUTO_TEST_SUITE(talents)

BOOST_AUTO_TEST_CASE(a_talent_is_asked_for)
{
    // Read on the network: the first rank of 586.
    std::vector<std::uint8_t> const sent{0x4A, 0x02, 0, 0, 0, 0, 0, 0};
    auto const read = read_learn_talent(sent);
    BOOST_TEST_REQUIRE(read.has_value());
    BOOST_TEST(read->talent == 586U);
    BOOST_TEST(read->rank == 0U);
    BOOST_TEST(write_learn_talent(*read) == sent);
    BOOST_TEST(!read_learn_talent(std::span{sent}.first(7)).has_value());
    auto longer = sent;
    longer.push_back(0);
    BOOST_TEST(!read_learn_talent(longer).has_value());
}

BOOST_AUTO_TEST_CASE(several_are)
{
    // Read on the network, too.
    std::vector<TalentWanted> const wanted{{1734, 2}, {1850, 2}};
    std::vector<std::uint8_t> const body{2, 0, 0, 0, 0xC6, 0x06, 0, 0, 2, 0, 0, 0, 0x3A, 0x07, 0, 0, 2, 0, 0, 0};
    BOOST_TEST(write_learn_talents(wanted) == body);
    BOOST_TEST((read_learn_talents(body).value() == wanted));
    BOOST_TEST(read_learn_talents(write_learn_talents({})).value().empty());
    // A count that its bytes do not bear out: no room is made for four thousand millions.
    BOOST_TEST(!read_learn_talents(std::vector<std::uint8_t>{0xFF, 0xFF, 0xFF, 0xFF}).has_value());
    BOOST_TEST(!read_learn_talents(std::vector<std::uint8_t>{1, 0, 0, 0, 1, 0, 0, 0}).has_value());
    BOOST_TEST(!read_learn_talents(std::vector<std::uint8_t>{1, 0}).has_value());
}

BOOST_AUTO_TEST_CASE(a_glyph_is_taken_out_and_all_is_forgotten)
{
    BOOST_TEST(read_remove_glyph(write_remove_glyph(5)).value() == 5U);
    BOOST_TEST(!read_remove_glyph(std::vector<std::uint8_t>{1}).has_value());
    // Read on the network: ten gold.
    BOOST_TEST(write_talent_wipe_confirm(0xF130001577000359ULL, 100'000) ==
               (std::vector<std::uint8_t>{0x59, 0x03, 0, 0x77, 0x15, 0, 0x30, 0xF1, 0xA0, 0x86, 1, 0}));
    BOOST_TEST(read_talent_wipe_confirm(std::vector<std::uint8_t>{0x59, 0x03, 0, 0x77, 0x15, 0, 0x30, 0xF1}).value() == 0xF130001577000359ULL);
    BOOST_TEST(!read_talent_wipe_confirm({}).has_value());
}

BOOST_AUTO_TEST_CASE(the_bar_of_the_other_set)
{
    std::vector<ActionButton> const one{{.button = 0, .action = 133, .type = 0}};
    {
        VersionOf const scope{Expansion::wotlk};
        BOOST_TEST(write_action_buttons_away().value() == std::vector<std::uint8_t>{2});
        auto const other = write_action_buttons(one, BarTold::other_talents).value();
        BOOST_TEST(other.size() == 577U);
        BOOST_TEST(other.at(0) == 1);
        BOOST_TEST(other.at(1) == 133);
        BOOST_TEST(write_action_buttons(one).value().at(0) == 0);
    }
    VersionOf const scope{Expansion::tbc};
    BOOST_TEST(!write_action_buttons_away().has_value());
    BOOST_TEST(write_action_buttons(one, BarTold::other_talents).value().at(0) == 133);
}

BOOST_AUTO_TEST_SUITE_END()
