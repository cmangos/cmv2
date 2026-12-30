// SPDX-License-Identifier: MIT
// To die and to live again: the packets as the official servers and the clients wrote them.
#include "Bytes.h"

#include "game/client/packets/Death.h"
#include "game/client/packets/Update.h"

#include <boost/test/unit_test.hpp>

using namespace cm::client;
using namespace cm::client::testing;
using Bytes = std::vector<std::uint8_t>;

namespace
{

constexpr std::array versions{Expansion::classic, Expansion::tbc, Expansion::wotlk};

} // namespace

BOOST_AUTO_TEST_SUITE(death)

BOOST_AUTO_TEST_CASE(where_its_corpse_is)
{
    auto const write = [](std::optional<WorldPlace> const& place) { return write_corpse_place(place); };
    for (auto const version : {Expansion::classic, Expansion::tbc})
    {
        VersionOf const scope{version};
        auto const at = same_bytes("01000000000bc4c5c508868e43a1e3bd4300000000", read_corpse_place, write).value();
        BOOST_TEST(at.map == 0U);
        BOOST_TEST(at.x == -6328.505, boost::test_tools::tolerance(0.01));
    }
    VersionOf const scope{Expansion::wotlk};
    WorldPlace const there{.map = 571, .x = 1, .y = 2, .z = 3};
    auto const body = write_corpse_place(there);
    BOOST_TEST(body.size() == 25U); // what carries it: nothing
    BOOST_TEST((read_corpse_place(body).value() == there));
    BOOST_TEST(write_corpse_place({}) == Bytes{0}, boost::test_tools::per_element());
}

BOOST_AUTO_TEST_CASE(the_small_ones)
{
    for (auto const version : versions)
    {
        VersionOf const scope{version};
        BOOST_TEST(write_reclaim_delay(30'000) == from_hex("30750000"), boost::test_tools::per_element());
        BOOST_TEST(write_release_place({}) == from_hex("ffffffff000000000000000000000000"), boost::test_tools::per_element());
        BOOST_TEST(write_release_place(WorldPlace{.map = 530, .x = 1, .y = 0, .z = 0}) == from_hex("120200000000803f0000000000000000"), boost::test_tools::per_element());
        BOOST_TEST(write_fall_damage(0x0A8198, 0x65) == from_hex("98810a000000000002650000000000000000000000"), boost::test_tools::per_element());
        BOOST_TEST(write_pre_resurrect(0x028003000022F2D4 & 0xFFFF) == from_hex("03d4f2"), boost::test_tools::per_element());
        BOOST_TEST(write_stop_mirror_timer(2) == from_hex("02000000"), boost::test_tools::per_element());
        BOOST_TEST(read_reclaim_corpse(from_hex("5e5c0b00000000f5")).value() == 0xF5000000000B5C5EU);
        BOOST_TEST(!read_reclaim_corpse(from_hex("5e5c0b00000000")).has_value());
        BOOST_TEST(!read_reclaim_corpse(from_hex("5e5c0b00000000f500")).has_value());
    }
}

BOOST_AUTO_TEST_CASE(an_offer_and_its_answer)
{
    for (auto const version : versions)
    {
        VersionOf const scope{version};
        // A player's name is left to the client to find; its text is never longer than its packet.
        BOOST_TEST(write_resurrect_request({.from = 0x0102, .name = {}}) == from_hex("0201000000000000" "01000000" "00" "00" "01"), boost::test_tools::per_element());
        BOOST_TEST(write_resurrect_request({.from = 0x0102, .name = "Ab", .by_a_healer = true, .after_the_delay = false}) ==
                       from_hex("0201000000000000" "03000000" "416200" "01" "00"),
            boost::test_tools::per_element());
        auto const read = same_bytes("af1c37030000800201", read_resurrect_response, [](ResurrectAnswer const& one) { return write_resurrect_response(one); });
        BOOST_TEST(read.accepted);
        BOOST_TEST(read.from == 0x0280000003371CAFU);
    }
}

BOOST_AUTO_TEST_CASE(it_walks_on_water)
{
    VersionOf const scope{Expansion::classic};
    BOOST_TEST(!read_water_walk_ack(from_hex("a241")).has_value());
    MoveOrderAck said{.guid = 7, .counter = 4, .movement = MovementInfo{}};
    said.movement->x = 5;
    auto body = write_move_order_ack(said);
    body.insert(body.end(), {0, 0, 0x80, 0x3F});
    auto const read = read_water_walk_ack(body);
    BOOST_TEST_REQUIRE(read.has_value());
    BOOST_TEST(read->guid == 7U);
    BOOST_TEST(read->movement.value().x == 5);
}

// Its place, then its values, read back as any object that comes into view.
BOOST_AUTO_TEST_CASE(a_corpse_comes_into_view)
{
    auto const guid = corpse_guid(0x4b77f);
    BOOST_TEST(guid == 0xF10000000004B77FU);
    for (auto const version : versions)
    {
        VersionOf const scope{version};
        Bytes block;
        std::string_view place;
        switch (version)
        {
        case Expansion::classic:
            write_create_corpse_block<Expansion::classic>(block, guid, 1, 2, 3, 0.5F);
            place = "02877fb704f1" "07" "50" "0000803f0000004000004040" "0000003f" "01000000";
            break;
        case Expansion::tbc:
            write_create_corpse_block<Expansion::tbc>(block, guid, 1, 2, 3, 0.5F);
            place = "02877fb704f1" "07" "58" "0000803f0000004000004040" "0000003f" "7fb70400" "000000f1";
            break;
        case Expansion::wotlk:
            write_create_corpse_block<Expansion::wotlk>(block, guid, 1, 2, 3, 0.5F);
            place = "02877fb704f1" "07" "4001" "00" "0000803f0000004000004040" "0000803f0000004000004040" "0000003f" "0000003f";
            break;
        }
        BOOST_TEST(block == from_hex(place), boost::test_tools::per_element());
        Bytes body{1, 0, 0, 0};
        if (version != Expansion::wotlk)
            body.push_back(0);
        body.insert(body.end(), block.begin(), block.end());
        std::array const values{IndexedValue{.index = 2, .value = 0x81}};
        write_values(body, values);
        auto const read = read_create_objects(body);
        BOOST_TEST_REQUIRE(read.has_value(), (read ? std::string{} : read.error()));
        BOOST_TEST(read->at(0).guid == guid);
        BOOST_TEST(read->at(0).type_id == 7);
        BOOST_TEST(read->at(0).movement.z == 3);
        BOOST_TEST(read->at(0).values.at(2) == 0x81U);
    }
}

BOOST_AUTO_TEST_SUITE_END()
