// SPDX-License-Identifier: MIT
// The dungeon finder with every service there is, and clients of 3.3.5a that look at what they are sent as the real one does.
#define BOOST_TEST_MODULE social_finder_play
#include <boost/test/included/unit_test.hpp>

#include "social/tests/SocialBench.h"

#include "game/client/packets/Lfg.h"

using namespace cm;
using namespace cm::map::test;
namespace lfg = cm::client::lfg;

BOOST_TEST_DONT_PRINT_LOG_VALUE(cm::client::Opcode)

namespace
{

constexpr auto wotlk = Expansion::wotlk;
constexpr std::uint32_t random_dungeon = 0x06000102;
constexpr std::uint32_t chasm = 0x01000004;
constexpr std::uint8_t T = 2;
constexpr std::uint8_t H = 4;
constexpr std::uint8_t D = 8;

void join(Player& player, std::uint32_t roles)
{
    player.send(Opcode::CMSG_LFG_JOIN, lfg::write_join({.roles = roles, .dungeons = {random_dungeon}}));
}

// The next update of its own, or of its group.
lfg::Update update(Player& player, bool party, std::uint8_t type)
{
    for (;;)
    {
        auto const body = player.wait_for(party ? Opcode::SMSG_LFG_UPDATE_PARTY : Opcode::SMSG_LFG_UPDATE_PLAYER);
        BOOST_REQUIRE_MESSAGE(body.has_value(), "no update of type " << static_cast<int>(type));
        if (auto read = lfg::read_update(*body, party).value(); read.type == type)
            return read;
    }
}

lfg::Proposal proposal(Player& player, std::uint8_t state)
{
    for (;;)
    {
        auto const body = player.wait_for(Opcode::SMSG_LFG_PROPOSAL_UPDATE);
        BOOST_REQUIRE(body.has_value());
        if (auto read = lfg::read_proposal(*body).value(); read.state == state)
            return read;
    }
}

void answer(Player& player, std::uint32_t id, bool accept)
{
    player.send(Opcode::CMSG_LFG_PROPOSAL_RESULT, lfg::write_answer({.id = id, .accept = accept ? std::uint8_t{1} : std::uint8_t{0}}));
}

} // namespace

BOOST_AUTO_TEST_SUITE(finding_a_dungeon)

BOOST_AUTO_TEST_CASE(five_who_did_not_know_each_other)
{
    SocialBench bench;
    std::vector<Player*> all;
    for (auto const* const name : {"Anna", "Bella", "Cora", "Dora", "Emma"})
        all.push_back(&bench.in_world(wotlk, name, 2)); // paladins: any role
    auto& anna = *all[0];
    // As a client does when it comes into the world, and when its window opens.
    anna.send(Opcode::CMSG_LFG_GET_STATUS);
    BOOST_TEST(static_cast<int>(update(anna, false, 14).waits) == 0);
    BOOST_TEST(static_cast<int>(update(anna, true, 14).waits) == 0);
    anna.send(Opcode::CMSG_LFG_GET_PLAYER_INFO);
    auto const info = lfg::read_player_info(anna.wait_for(Opcode::SMSG_LFG_PLAYER_INFO).value()).value();
    BOOST_TEST(info.random == (std::vector{random_dungeon}), boost::test_tools::per_element());
    BOOST_TEST_REQUIRE(info.closed.size() == 1U);
    BOOST_TEST(info.closed[0].why == 2U);

    for (std::size_t i = 0; i < all.size(); ++i)
        join(*all[i], i == 0 ? T | 1 : i == 1 ? H : D);
    BOOST_TEST(lfg::read_join_answer(anna.wait_for(Opcode::SMSG_LFG_JOIN_RESULT).value())->result == 0U);
    BOOST_TEST(static_cast<int>(update(anna, false, 5).queued) == 1);
    std::uint32_t id = 0;
    for (auto* const player : all)
    {
        BOOST_TEST(static_cast<int>(update(*player, false, 13).queued) == 0);
        auto const asked = proposal(*player, 0);
        BOOST_TEST_REQUIRE(asked.players.size() == 5U);
        BOOST_TEST(asked.dungeon == random_dungeon);
        BOOST_TEST(static_cast<int>(asked.silent) == 0);
        id = asked.id;
    }
    for (auto* const player : all)
        answer(*player, id, true);
    for (auto* const player : all)
    {
        (void)proposal(*player, 2);
        // The first update after it: the one that says that it is a success.
        BOOST_TEST(player->wait_for(Opcode::SMSG_LFG_UPDATE_PLAYER).value() == (std::vector<std::uint8_t>{10, 0}));
        BOOST_TEST(player->wait_for(Opcode::SMSG_LFG_UPDATE_PLAYER).value() == (std::vector<std::uint8_t>{7, 0}));
        BOOST_TEST(player->wait_for(Opcode::SMSG_LFG_UPDATE_PARTY).value() == (std::vector<std::uint8_t>{7, 0}));
        auto const list = SocialBench::group(*player, [](client::GroupList const& its) { return its.members.size() == 4 && its.dungeon != 0 && its.loot_method == 4; });
        BOOST_TEST(list.list.dungeon == chasm);
        BOOST_TEST(list.list.leader == bench.guid(wotlk, "Anna"));
        BOOST_TEST(static_cast<int>(list.dungeon_roles) == (player == all[0] ? T | 1 : player == all[1] ? H : D));
    }
    SocialBench::talk(*all[4], ChatType::CHAT_MSG_PARTY, "Hello");
    BOOST_TEST(SocialBench::line(anna, ChatType::CHAT_MSG_PARTY).text == "Hello"); // a group for good

    // One is put out by the others.
    bytes::Writer w{32};
    w.u64(bench.guid(wotlk, "Emma"));
    w.cstring("asleep");
    anna.send(Opcode::CMSG_GROUP_UNINVITE_GUID, std::move(w).take());
    for (std::size_t i = 1; i <= 2; ++i)
    {
        auto const vote = lfg::read_boot_vote(all[i]->wait_for(Opcode::SMSG_LFG_BOOT_PLAYER).value()).value();
        BOOST_TEST(vote.reason == "asleep");
        BOOST_TEST(vote.victim == bench.guid(wotlk, "Emma"));
        BOOST_TEST(vote.needed == 3U);
        all[i]->send(Opcode::CMSG_LFG_BOOT_PLAYER_VOTE, {1});
    }
    BOOST_TEST(all[4]->wait_for(Opcode::SMSG_GROUP_UNINVITE).has_value());
    BOOST_TEST(anna.wait_for(Opcode::SMSG_LFG_OFFER_CONTINUE).value() == lfg::write_dungeon(chasm));
    SocialBench::group_of(anna, 3);
}

BOOST_AUTO_TEST_CASE(two_who_are_together_and_one_who_says_no)
{
    SocialBench bench;
    std::vector<Player*> all;
    for (auto const* const name : {"Anna", "Bella", "Cora", "Dora", "Emma"})
        all.push_back(&bench.in_world(wotlk, name, 2));
    auto& anna = *all[0];
    auto& bella = *all[1];
    SocialBench::invite(anna, bella, "Bella");
    SocialBench::group_of(anna, 1);
    SocialBench::group_of(bella, 1);
    join(anna, T | 1);
    BOOST_TEST(static_cast<int>(update(bella, true, 5).joined) == 0);
    auto const check = lfg::read_role_check(bella.wait_for(Opcode::SMSG_LFG_ROLE_CHECK_UPDATE).value()).value();
    BOOST_TEST(check.state == 2U);
    BOOST_TEST(static_cast<int>(check.begins) == 1);
    BOOST_TEST(check.members.size() == 2U);
    bella.send(Opcode::CMSG_LFG_SET_ROLES, {H});
    BOOST_TEST(lfg::read_role_chosen(anna.wait_for(Opcode::SMSG_ROLE_CHOSEN).value())->roles == H);
    BOOST_TEST(static_cast<int>(update(anna, true, 12).queued) == 1);
    for (std::size_t i = 2; i < 5; ++i)
        join(*all[i], D);
    auto const asked = proposal(bella, 0);
    BOOST_TEST(static_cast<int>(asked.players[0].same_group) == 1);
    BOOST_TEST(static_cast<int>(asked.players[4].same_group) == 0);
    answer(*all[4], asked.id, false);
    BOOST_TEST(static_cast<int>(update(*all[4], false, 8).waits) == 0);
    BOOST_TEST(static_cast<int>(proposal(bella, 1).players[4].answered) == 1);
    BOOST_TEST(static_cast<int>(update(bella, true, 12).queued) == 1);
    // It asks again: another proposal, which the client shows because its number is new.
    join(*all[4], D);
    (void)proposal(anna, 1); // the first one
    auto const second = proposal(anna, 0);
    BOOST_TEST(second.id != asked.id);
    for (auto* const player : all)
        answer(*player, second.id, true);
    BOOST_TEST(static_cast<int>(update(anna, true, 10).waits) == 0);
    BOOST_TEST(SocialBench::group(*all[4], [](client::GroupList const& its) { return its.members.size() == 4; }).list.leader == bench.guid(wotlk, "Anna"));
    SocialBench::group_of(anna, 4);
}

// Those who waited are told that they do no more, and may ask again when it is back.
BOOST_AUTO_TEST_CASE(the_social_service_falls)
{
    SocialBench bench;
    auto& anna = bench.in_world(wotlk, "Anna", 2);
    auto& bella = bench.in_world(wotlk, "Bella", 2);
    join(anna, T);
    BOOST_TEST(static_cast<int>(update(anna, false, 5).queued) == 1);
    bench.kill_social();
    BOOST_TEST(static_cast<int>(update(anna, false, 7).waits) == 0);
    join(bella, H);
    BOOST_TEST(bella.wait_for(Opcode::SMSG_NOTIFICATION).has_value());
    BOOST_TEST(static_cast<int>(update(bella, false, 6).waits) == 0);
    bench.start_social();
    BOOST_REQUIRE(eventually([&] { return bench.people() == 2; }));
    join(anna, T);
    BOOST_TEST(static_cast<int>(update(anna, false, 5).queued) == 1);
}

// The same numbers are of other packets before 3.3.5a: the finder answers none of them.
BOOST_AUTO_TEST_CASE(the_versions_before)
{
    SocialBench bench;
    auto& anna = bench.in_world(Expansion::tbc, "Anna");
    anna.send(Opcode::CMSG_LFG_SET_AUTOJOIN);
    anna.send(Opcode::CMSG_SET_LFG_COMMENT, {0});
    BOOST_TEST(anna.heard());
}

BOOST_AUTO_TEST_SUITE_END()
