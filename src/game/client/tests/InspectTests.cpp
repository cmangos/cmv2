// SPDX-License-Identifier: MIT
// To look at another player, and what one chooses to show: titles, helm, cloak, reputations.
#include "game/client/packets/Inspect.h"
#include "game/client/packets/Looks.h"
#include "game/client/packets/WorldInfo.h"
#include "game/client/testing/ScopedVersion.h"

#include "Bytes.h"

using namespace cm::client;
using namespace cm::client::testing;
using cm::link::Expansion;
using Bytes = std::vector<std::uint8_t>;

BOOST_AUTO_TEST_SUITE(inspect)

// As an official server sent it, but for the GUIDs: 25 talents, 6 glyphs, 17 items with enchantments, gems, suffixes and those who made them.
BOOST_AUTO_TEST_CASE(what_a_client_of_3_x_is_told_of_another)
{
    ScopedVersion const version{Expansion::wotlk};
    constexpr std::string_view official =
        "c701020380060000000001001640050000044505"
        "0000040e07000002410500000057060000041c070000021207000001190500000256060000041a05000002b508000002b4080000022905000002170500000411070000021407"
        "000002130700000215070000042a050000005f0800000260080000026108000000066d010000b7016901b8017001f7ff06006cb000002d00e90e2c0e9a0dd30a000000001eeb"
        "7be69e00000000000000000000008fb200000100aa0b000000402a69352c9b00000100b40c000000c0c39130529b00004400840d910e000000600a9b2240b400002d00ef0ea4"
        "0d8b0d170d000000800b9c24c1b00000000000000080f3475ff5b00000000000000000029f4f6fb200002500a20c9a0dc30c00000000b0e7458a9c0000000000000000b299a3"
        "0d9f0000000000000000000000b39d00000000000000805d0f33ec9e00000000000000000000003a9d000001004b04000000603a3957c49d00000100f30e0000008e000000c1"
        "9d00000100180e00000000ea897dad7a00000000000000a9bc3ee0";
    auto const read = read_inspect_results(from_hex(official));
    BOOST_TEST_REQUIRE(read.has_value(), (read ? std::string{} : read.error()));
    BOOST_TEST(read->guid == 0x0680000000030201U);
    BOOST_TEST(read->specs.at(0).talents.size() == 22U);
    BOOST_TEST(read->specs.at(0).glyphs.at(5) == 0x0170U);
    BOOST_TEST(read->worn.size() == 17U);
    BOOST_TEST(read->worn.front().enchantments.at(0) == 0x0EE9U);
    auto const again = write_inspect_results(read->guid, read->points, read->active, read->specs, read->worn);
    BOOST_TEST_REQUIRE(again.has_value());
    BOOST_TEST(*again == from_hex(official), boost::test_tools::per_element());
}

BOOST_AUTO_TEST_CASE(what_its_client_could_not_hold_is_not_written)
{
    ScopedVersion const version{Expansion::wotlk};
    std::vector<TalentSpec> const one(1);
    auto const written = [&](std::vector<InspectedItem> const& worn) { return write_inspect_results(5, 0, 0, one, worn).has_value() && write_inspect_worn(5, worn).has_value(); };
    BOOST_TEST(written({}));
    BOOST_TEST(written({{.slot = 0, .entry = 1}, {.slot = 18, .entry = 1}}));
    BOOST_TEST(!written({{.slot = 19, .entry = 1}}));
    BOOST_TEST(!written({{.slot = 3, .entry = 1}, {.slot = 3, .entry = 1}}));
    BOOST_TEST(!written({{.slot = 4, .entry = 1}, {.slot = 3, .entry = 1}}));
    BOOST_TEST(!write_inspect_results(5, 0, 0, std::vector<TalentSpec>(3), {}).has_value());
    BOOST_TEST(!write_inspect_results(5, 0, 1, one, {}).has_value());
    InspectedItem all{.slot = 18, .entry = 7, .random_property = 0xFFD7, .creator = 0x0102030405060708, .suffix_factor = 9};
    all.enchantments.fill(3);
    auto const read = read_inspect_worn(write_inspect_worn(0xF00000000000000F, std::vector{all}).value());
    BOOST_TEST_REQUIRE(read.has_value());
    BOOST_TEST((read->worn == std::vector{all}));
}

BOOST_AUTO_TEST_CASE(the_others_answers)
{
    {
        ScopedVersion const version{Expansion::classic};
        BOOST_TEST(write_inspect_no_honour(0x0102).size() == 50U);
        BOOST_TEST(!write_inspect_worn(5, {}).has_value());
    }
    {
        ScopedVersion const version{Expansion::tbc};
        auto const honour = write_inspect_no_honour(0x0102);
        BOOST_TEST(honour.size() == 25U);
        BOOST_TEST(read_inspect(std::span{honour}.first(8)).value() == 0x0102U);
        // As the official one of 2.4.0: a packed GUID, a size, as many bytes.
        BOOST_TEST(write_inspect_talents(0x0102, Bytes{4, 1}) == (Bytes{3, 2, 1, 2, 0, 0, 0, 4, 1}), boost::test_tools::per_element());
    }
    ScopedVersion const version{Expansion::wotlk};
    BOOST_TEST(write_inspect_no_achievements(0x0102) == (Bytes{3, 2, 1, 255, 255, 255, 255, 255, 255, 255, 255}), boost::test_tools::per_element());
    BOOST_TEST(read_inspect_achievements(Bytes{3, 2, 1}).value() == 0x0102U);
    BOOST_TEST(!read_inspect_achievements(Bytes{3, 2}).has_value());
    BOOST_TEST(!read_inspect_achievements(Bytes{3, 2, 1, 0}).has_value());
    BOOST_TEST(!read_inspect(Bytes(7)).has_value());
    BOOST_TEST(!read_inspect(Bytes(9)).has_value());
}

BOOST_AUTO_TEST_CASE(what_one_shows)
{
    BOOST_TEST(read_set_title(write_set_title(98)).value() == 98);
    BOOST_TEST(read_set_title(Bytes{255, 255, 255, 255}).value() == -1);
    BOOST_TEST(!read_set_title(Bytes(3)).has_value());
    BOOST_TEST(!read_set_title(Bytes(5)).has_value());
    BOOST_TEST(write_title_earned(110, true) == (Bytes{110, 0, 0, 0, 1, 0, 0, 0}), boost::test_tools::per_element());
    BOOST_TEST(read_showing(Bytes{1}).value());
    BOOST_TEST(!read_showing(Bytes{0}).value());
    BOOST_TEST(!read_showing({}).has_value());
    BOOST_TEST(!read_showing(Bytes{2}).has_value());
    BOOST_TEST(!read_showing(Bytes{1, 0}).has_value());
}

BOOST_AUTO_TEST_CASE(what_is_won_with_a_faction)
{
    std::array const won{FactionChange{35, -506}, FactionChange{19, 1}};
    Bytes const changes{2, 0, 0, 0, 35, 0, 0, 0, 0x06, 0xFE, 0xFF, 0xFF, 19, 0, 0, 0, 1, 0, 0, 0};
    for (auto const& [expansion, head] : {std::pair{Expansion::classic, 0U}, std::pair{Expansion::tbc, 4U}, std::pair{Expansion::wotlk, 5U}})
    {
        ScopedVersion const version{expansion};
        Bytes expected(head);
        if (head == 5)
            expected.back() = 1;
        expected.insert(expected.end(), changes.begin(), changes.end());
        BOOST_TEST(write_faction_standing(won) == expected, boost::test_tools::per_element());
        BOOST_TEST(write_faction_at_war(35, 3) == (Bytes{35, 0, 0, 0, 3}), boost::test_tools::per_element());
    }
}

BOOST_AUTO_TEST_SUITE_END()
