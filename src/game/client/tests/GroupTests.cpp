// SPDX-License-Identifier: MIT
// The groups in every version, byte for byte as each client reads them.
#include "game/client/packets/Group.h"
#include "game/client/testing/ScopedVersion.h"
#include "game/client/tests/Bytes.h"

#include <boost/test/unit_test.hpp>

using namespace cm::client;
using testing::ScopedVersion;
using testing::from_hex;

namespace
{

constexpr std::array versions{Expansion::classic, Expansion::tbc, Expansion::wotlk};

// Anna (1) leads, Bella (2) assists in the second subgroup, Cora (3) does not play.
GroupList raid()
{
    return {.raid = true, .group = 7, .leader = 1, .loot_method = 2, .looter = 1, .loot_threshold = 3, .dungeon_difficulty = 1, .raid_difficulty = 2,
        .members = {{"Anna", 1, true, 0, 0}, {"Bella", 2, true, 1, member_role::assistant}, {"Cora", 3, false, 0, 0}}};
}

} // namespace

BOOST_AUTO_TEST_SUITE(groups)

BOOST_AUTO_TEST_CASE(the_list_as_each_client_reads_it)
{
    auto const per_element = boost::test_tools::per_element();
    {
        ScopedVersion scope{Expansion::classic};
        BOOST_TEST(write_group_list(raid(), 2) == from_hex("01" "81" "02000000"
                                                           "416e6e6100" "0100000000000000" "01" "00"
                                                           "436f726100" "0300000000000000" "00" "00"
                                                           "0100000000000000" "02" "0100000000000000" "03" "00"),
            per_element);
        BOOST_TEST(write_group_list({}, 2) == from_hex("00" "00" "00000000" "0000000000000000"), per_element);
    }
    {
        ScopedVersion scope{Expansion::tbc};
        BOOST_TEST(write_group_list(raid(), 1) == from_hex("01" "00" "00" "00" "0700000000000000" "02000000"
                                                           "42656c6c6100" "0200000000000000" "01" "01" "01"
                                                           "436f726100" "0300000000000000" "00" "00" "00"
                                                           "0100000000000000" "02" "0100000000000000" "03" "01"),
            per_element);
        BOOST_TEST(write_group_list({}, 1) == from_hex("00000000" "0000000000000000" "00000000" "0000000000000000"), per_element);
    }
    {
        ScopedVersion scope{Expansion::wotlk};
        BOOST_TEST(write_group_list(raid(), 2) == from_hex("02" "01" "01" "00" "0700000000000000" "00000000" "02000000"
                                                           "416e6e6100" "0100000000000000" "01" "00" "00" "00"
                                                           "436f726100" "0300000000000000" "00" "00" "00" "00"
                                                           "0100000000000000" "02" "0100000000000000" "03" "01" "02" "00"),
            per_element);
        BOOST_TEST(write_group_list({}, 2) == from_hex("00000000" "0000000000000000" "00000000" "00000000" "0000000000000000"), per_element);
    }
}

// A party of the dungeon finder is another kind of group in 3.3.5a: its window, and what each plays. The others have none.
BOOST_AUTO_TEST_CASE(a_party_of_the_dungeon_finder)
{
    auto const per_element = boost::test_tools::per_element();
    GroupList list{.group = 7, .leader = 1, .loot_method = 4, .loot_threshold = 2, .dungeon = 0x010000CC, .members = {{"Anna", 1, true, 0, 0, 5}, {"Bella", 2, true, 0, 0, 2}}};
    ScopedVersion scope{Expansion::wotlk};
    auto const written = write_group_list(list, 2);
    BOOST_TEST(written == from_hex("0c" "00" "00" "02" "00" "cc000001" "0700000000000000" "00000000" "01000000"
                                   "416e6e6100" "0100000000000000" "01" "00" "00" "05"
                                   "0100000000000000" "04" "0000000000000000" "02" "00" "00" "00"),
        per_element);
    auto const read = read_group_list(written);
    BOOST_TEST_REQUIRE(read.has_value());
    BOOST_TEST(read->list.dungeon == 0x010000CCU);
    BOOST_TEST(!read->list.raid);
    BOOST_TEST(read->dungeon_roles == 2U);
    BOOST_TEST(read->list.members.at(0).dungeon_roles == 5U);
    list.raid = true;
    BOOST_TEST(write_group_list(list, 2)[0] == 0x02U);
    list.raid = false;
    list.members.pop_back();
    BOOST_TEST(write_group_list(list, 1)[0] == 0U); // no group any more
    ScopedVersion older{Expansion::tbc};
    list.members.push_back({"Bella", 2, true, 0, 0, 2});
    BOOST_TEST(write_group_list(list, 2)[0] == 0U);
}

// Past 39 others, the clients write over their own memory; itself in the list, a hole in it.
BOOST_AUTO_TEST_CASE(never_too_many_and_never_itself)
{
    for (auto const version : versions)
    {
        ScopedVersion scope{version};
        GroupList list;
        list.raid = true;
        list.group = 1;
        list.leader = 5;
        for (std::uint32_t i = 1; i <= 60; ++i)
            list.members.push_back({"M", i, true, 0, 0});
        auto const read = read_group_list(write_group_list(list, 5));
        BOOST_TEST_REQUIRE(read.has_value());
        BOOST_TEST(read->list.members.size() == max_group_others);
        for (auto const& one : read->list.members)
            BOOST_TEST(one.guid != 5u);
    }
}

BOOST_AUTO_TEST_CASE(what_is_written_is_read)
{
    for (auto const version : versions)
    {
        ScopedVersion scope{version};
        auto const read = read_group_list(write_group_list(raid(), 3));
        BOOST_TEST_REQUIRE(read.has_value());
        BOOST_TEST(read->subgroup == 0u);
        BOOST_TEST(read->list.raid);
        BOOST_TEST_REQUIRE(read->list.members.size() == 2u);
        BOOST_TEST(read->list.members[1].name == "Bella");
        BOOST_TEST(read->list.members[1].subgroup == 1u);
        BOOST_TEST(read->list.members[1].flags == member_role::assistant);
        BOOST_TEST(read->list.leader == 1u);
        BOOST_TEST(read->list.looter == 1u);
    }
}

BOOST_AUTO_TEST_CASE(the_lines_of_a_group)
{
    auto const per_element = boost::test_tools::per_element();
    for (auto const version : versions)
    {
        ScopedVersion scope{version};
        bool const wotlk = version == Expansion::wotlk;
        bool const classic = version == Expansion::classic;
        BOOST_TEST(write_group_invite("Anna") == from_hex(wotlk ? "01" "416e6e6100" "00000000" "00" "00000000" : "416e6e6100"), per_element);
        BOOST_TEST(write_party_result(PartyOperation::invite, "", PartyResult::raid_level)[5] == 25u);
        BOOST_TEST(write_group_name("Anna") == from_hex("416e6e6100"), per_element);
        // "You are not the leader": 6 in 1.12.1, 7 since.
        BOOST_TEST(write_party_result(PartyOperation::invite, "Bo", PartyResult::not_leader) ==
                       from_hex(classic ? "00000000" "426f00" "06000000" : wotlk ? "00000000" "426f00" "07000000" "00000000" : "00000000" "426f00" "07000000"),
            per_element);
        BOOST_TEST(write_party_result(PartyOperation::leave, "", PartyResult::ok) ==
                       from_hex(wotlk ? "02000000" "00" "00000000" "00000000" : "02000000" "00" "00000000"),
            per_element);
        BOOST_TEST(write_party_result(PartyOperation::invite, "", PartyResult::not_in_your_party)[5] == 2u); // the same in all
        BOOST_TEST(write_raid_icon(9, {.icon = 3, .target = 0x1122}) ==
                       from_hex(wotlk ? "00" "0900000000000000" "03" "2211000000000000" : "00" "03" "2211000000000000"),
            per_element);
        BOOST_TEST(write_ready_check(9) == from_hex(classic ? "" : "0900000000000000"), per_element);
    }
    std::vector<RaidIconSet> const icons{{.icon = 7, .target = 1}};
    BOOST_TEST(write_raid_icons(icons) == from_hex("01" "07" "0100000000000000"), per_element);
    BOOST_TEST(write_ready_answer(9, true) == from_hex("0900000000000000" "01"), per_element);
    BOOST_TEST(write_roll(1, 100, 42, 9) == from_hex("01000000" "64000000" "2a000000" "0900000000000000"), per_element);
    BOOST_TEST(write_minimap_ping(9, 1.0F, -2.0F) == from_hex("0900000000000000" "0000803f" "000000c0"), per_element);
}

BOOST_AUTO_TEST_CASE(how_a_member_is)
{
    auto const per_element = boost::test_tools::per_element();
    MemberStatsLine zone;
    zone.zone = 40;
    MemberStatsLine const some{.status = 0x49, .health = 70'000, .max_health = 70'001, .power_type = 0, .power = 5, .max_power = 6, .level = 80, .zone = 12,
        .position = MemberStatsLine::Position{.x = -9000.0F, .y = 100.0F}};
    {
        ScopedVersion scope{Expansion::classic}; // health does not go past what it holds
        BOOST_TEST(write_member_stats(2, some, true) ==
                       from_hex("0102" "ff010000" "49" "ffff" "ffff" "00" "0500" "0600" "5000" "0c00" "d8dc" "6400"), per_element);
    }
    {
        ScopedVersion scope{Expansion::tbc};
        BOOST_TEST(write_member_stats(2, some, true) ==
                       from_hex("0102" "ff010000" "4900" "ffff" "ffff" "00" "0500" "0600" "5000" "0c00" "d8dc" "6400"), per_element);
    }
    {
        ScopedVersion scope{Expansion::wotlk};
        BOOST_TEST(write_member_stats(2, some, true) ==
                       from_hex("00" "0102" "ff010000" "4900" "70110100" "71110100" "00" "0500" "0600" "5000" "0c00" "d8dc" "6400"), per_element);
        BOOST_TEST(write_member_stats(2, zone, false) == from_hex("0102" "80000000" "2800"), per_element);
    }
}

BOOST_AUTO_TEST_CASE(what_the_clients_ask)
{
    BOOST_TEST(read_group_name(from_hex("416e6e6100")).value() == "Anna");
    BOOST_TEST(read_group_name(from_hex("416e6e610000000000")).value() == "Anna"); // 3.3.5a's
    BOOST_TEST(!read_group_name(from_hex("416e6e61")));
    BOOST_TEST(read_group_guid(from_hex("0200000000000000")).value() == 2u);
    BOOST_TEST(read_group_guid(from_hex("020000000000000000")).value() == 2u); // with an empty reason
    BOOST_TEST(!read_group_guid(from_hex("02000000")));
    auto const loot = read_loot_rules(from_hex("02000000" "0300000000000000" "04000000"));
    BOOST_TEST_REQUIRE(loot.has_value());
    BOOST_TEST(loot->method == 2u);
    BOOST_TEST(loot->looter == 3u);
    BOOST_TEST(loot->threshold == 4u);
    BOOST_TEST(read_subgroup_change(from_hex("426f00" "03"))->subgroup == 3u);
    BOOST_TEST(read_subgroup_swap(from_hex("426f00" "416e00"))->second == "An");
    BOOST_TEST(read_assistant_change(from_hex("0200000000000000" "01"))->on);
    auto const tank = read_party_assignment(from_hex("00" "01" "0200000000000000"));
    BOOST_TEST_REQUIRE(tank.has_value());
    BOOST_TEST(tank->role == member_role::main_tank);
    BOOST_TEST(tank->guid == 2u);
    BOOST_TEST(!read_party_assignment(from_hex("02" "01" "0200000000000000")));
    BOOST_TEST(!read_raid_icon(from_hex("ff"))->set);
    BOOST_TEST(read_raid_icon(from_hex("03" "0900000000000000"))->set->target == 9u);
    BOOST_TEST(!read_ready_check({})->answer);
    BOOST_TEST(read_ready_check(from_hex("01"))->answer.value());
    BOOST_TEST(read_roll(from_hex("01000000" "64000000"))->max == 100u);
    BOOST_TEST(read_minimap_ping(from_hex("0000803f" "000000c0"))->y == -2.0F);
    BOOST_TEST(!read_minimap_ping(from_hex("0000c07f" "000000c0"))); // not a number
}

BOOST_AUTO_TEST_SUITE_END()
