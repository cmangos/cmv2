// SPDX-License-Identifier: MIT
// The dungeon finder of 3.3.5a, byte for byte: packets of the official servers and of their clients (with other numbers for the players).
#include "game/client/packets/Lfg.h"
#include "game/client/tests/Bytes.h"

#include <algorithm>

using namespace cm::client;
using namespace cm::client::lfg;
using testing::from_hex;

namespace
{

// As testing::same_bytes(), for readers that say nothing but no.
template <class Read, class Write>
auto same(std::string_view hex, Read read, Write write)
{
    auto const official = from_hex(hex);
    auto const value = read(official);
    BOOST_TEST_REQUIRE(value.has_value(), hex);
    BOOST_TEST(write(*value) == official, boost::test_tools::per_element());
    for (std::size_t size = 0; size < official.size(); ++size)
        BOOST_TEST(!read(std::span{official}.first(size)).has_value(), hex << " cut at " << size);
    std::vector<std::uint8_t> longer(official.size() + 1);
    std::ranges::copy(official, longer.begin());
    BOOST_TEST(!read(longer).has_value());
    return *value;
}

auto const each = boost::test_tools::per_element();

} // namespace

BOOST_AUTO_TEST_SUITE(dungeon_finder)

BOOST_AUTO_TEST_CASE(what_a_client_asks)
{
    auto const join = same("02000000" "00" "00" "01" "03010006" "03" "000000" "00", read_join, write_join);
    BOOST_TEST(join.roles == 2U);
    BOOST_TEST(join.dungeons == (std::vector<std::uint32_t>{0x06000103}), each);
    auto const answer = same("404f0000" "01", read_answer, write_answer);
    BOOST_TEST(answer.id == 0x4F40U);
    BOOST_TEST(answer.accept == 1U);
    BOOST_TEST(read_byte(from_hex("02")).value() == 2U);
    BOOST_TEST(!read_byte({}).has_value());
    BOOST_TEST(!read_byte(from_hex("0202")).has_value());
    BOOST_TEST(read_dungeon(from_hex("c4000002")).value() == 0x020000C4U);
    BOOST_TEST(!read_join(from_hex("02000000" "00" "00" "ff" "03010006")).has_value()); // more than there are
}

BOOST_AUTO_TEST_CASE(whether_it_waits)
{
    auto const player = [](auto body) { return read_update(body, false); };
    auto const party = [](auto body) { return read_update(body, true); };
    auto const to_player = [](Update const& it) { return write_update(it, false); };
    auto const to_party = [](Update const& it) { return write_update(it, true); };

    auto const alone = same("05" "01" "01" "0000" "01" "03010006" "00", player, to_player);
    BOOST_TEST(alone.type == static_cast<std::uint8_t>(UpdateType::asked));
    BOOST_TEST(alone.queued == 1U);
    BOOST_TEST(alone.dungeons == (std::vector<std::uint32_t>{0x06000103}), each);
    (void)same("0a00", player, to_player);
    (void)same("0d" "01" "00" "0000" "01" "03010006" "00", player, to_player);
    auto const checked = same("05" "01" "00" "00" "0000" "000000" "01" "96000001" "00", party, to_party);
    BOOST_TEST(checked.joined == 0U);
    BOOST_TEST(same("0c" "01" "01" "01" "0000" "000000" "01" "96000001" "00", party, to_party).queued == 1U);
    (void)same("0700", party, to_party);
}

BOOST_AUTO_TEST_CASE(the_queue)
{
    auto const times = same("03010000" "22000000" "44010000" "22000000" "03000000" "72020000" "00" "01" "00" "01000000", read_queue_times, write_queue_times);
    BOOST_TEST(times.dungeon == 0x103U);
    BOOST_TEST(times.mine == 34);
    BOOST_TEST(times.damage == 0x272);
    BOOST_TEST(times.healers_needed == 1U);
    BOOST_TEST(times.since == 1U);
    BOOST_TEST(write_queue_times({}).size() == 31U);
    BOOST_TEST(read_queue_times(write_queue_times({}))->tank == -1);
}

BOOST_AUTO_TEST_CASE(the_roles)
{
    auto const write = [](RoleCheck const& it) { return write_role_check(it).value(); };
    auto const refused = same("06000000" "00" "01" "ca000001" "04" "0100000000000000" "01" "02000000" "46" "0200000000000000" "01" "0c000000" "46"
                              "0300000000000000" "01" "08000000" "46" "0400000000000000" "01" "00000000" "46",
        read_role_check, write);
    BOOST_TEST(refused.state == 6U);
    BOOST_TEST_REQUIRE(refused.members.size() == 4U);
    BOOST_TEST(refused.members[3].answered == 1U);
    BOOST_TEST(refused.members[3].roles == 0U);
    BOOST_TEST(refused.members[0].level == 70U);
    (void)same("02000000" "01" "01" "05010006" "02" "0100000000000000" "01" "02000000" "46" "0200000000000000" "00" "00000000" "46", read_role_check, write);
    BOOST_TEST(!write_role_check({}).has_value()); // the client would crash

    BOOST_TEST(same("0500000000000000" "01" "08000000", read_role_chosen, write_role_chosen).roles == 8U);
    (void)same("0500000000000000" "00" "00000000", read_role_chosen, write_role_chosen);
}

BOOST_AUTO_TEST_CASE(a_proposal)
{
    auto const asked = same("03010006" "00" "404f0000" "00000000" "00" "05" "03000000" "0100000000" "04000000" "0000000000" "08000000" "0000000000"
                            "08000000" "0000000000" "08000000" "0000000000",
        read_proposal, write_proposal);
    BOOST_TEST(asked.id == 0x4F40U);
    BOOST_TEST(asked.players[0].self == 1U);
    auto const failed = same("ca000001" "01" "244b0100" "00000000" "01" "05" "03000000" "0101010101" "04000000" "0001000100" "08000000" "0001010101"
                             "08000000" "0001010101" "08000000" "0001010101",
        read_proposal, write_proposal);
    BOOST_TEST(failed.silent == 1U);
    BOOST_TEST(failed.players[1].answered == 1U);
    BOOST_TEST(failed.players[1].accepted == 0U);
    BOOST_TEST(failed.players[1].in_dungeon == 1U);
    BOOST_TEST(failed.players[1].same_group == 0U);
    Proposal six;
    six.players.resize(6);
    BOOST_TEST(read_proposal(write_proposal(six))->players.size() == max_players);
}

BOOST_AUTO_TEST_CASE(a_vote)
{
    auto const over = same("00" "01" "01" "0700000000000000" "04000000" "03000000" "19000000" "03000000" "00", read_boot_vote, write_boot_vote);
    BOOST_TEST(over.votes == 4U);
    BOOST_TEST(over.agree == 3U);
    BOOST_TEST(over.seconds == 25U);
    BootVote vote;
    vote.reason = std::string(300, 'x');
    BOOST_TEST(read_boot_vote(write_boot_vote(vote))->reason.size() == 255U);
}

BOOST_AUTO_TEST_CASE(what_is_closed)
{
    (void)same("00000000" "00000000", read_join_answer, write_join_answer);
    (void)same("01000000" "06000000", read_join_answer, write_join_answer);
    auto const party = same("06000000" "00000000" "01" "0700000000000000" "01000000" "05010006" "02000000", read_join_answer, write_join_answer);
    BOOST_TEST(party.closed.at(0).dungeons.at(0).why == 2U);
    JoinAnswer other{.result = 5, .check = 0, .closed = {{7, {}}}};
    BOOST_TEST(write_join_answer(other).size() == 8U); // the client would read it as the next packet's

    (void)same("03" "0100000000000000" "00000000" "0200000000000000" "00000000" "0300000000000000" "00000000", read_party_info, write_party_info);
    auto const info = same("01" "05010006" "00" "00000000" "00000000" "00000000" "00000000" "00" "02000000" "d9000005" "06000000" "ab000001" "03000000",
        read_player_info, write_player_info);
    BOOST_TEST(info.random == (std::vector<std::uint32_t>{0x06000105}), each);
    BOOST_TEST(info.closed.at(1).dungeon == 0x010000ABU);
    BOOST_TEST(write_dungeon(0x01000096) == from_hex("96000001"), each);
    BOOST_TEST(write_no_search_results(0x020000C4) == from_hex("02000000" "c4000000" "00" "00000000" "00000000" "00000000" "00000000"), each);
}

BOOST_AUTO_TEST_SUITE_END()
