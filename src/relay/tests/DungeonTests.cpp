// SPDX-License-Identifier: MIT
// The dungeon finder, translated: what a client of 3.3.5a asks, and what it is shown, each time as one alone or as one of a group.
#include "relay/Dungeons.h"

#include "game/client/Version.h"
#include "game/client/packets/Lfg.h"

#include <boost/test/unit_test.hpp>

using namespace cm;
using namespace cm::relay;
namespace msg = link::msg;
namespace lfg = client::lfg;
using client::Opcode;
using client::VersionOf;
using link::Expansion;
using msg::DungeonEventKind;
using msg::DungeonJoin;
using msg::DungeonStatus;
using msg::DungeonVerb;
using namespace std::chrono_literals;

BOOST_TEST_DONT_PRINT_LOG_VALUE(cm::client::Opcode)

namespace
{

constexpr std::uint32_t random_80 = 0x06000105;

std::vector<Opcode> opcodes(std::vector<ChatPacket> const& packets)
{
    std::vector<Opcode> out;
    for (auto const& one : packets)
        out.push_back(one.opcode);
    return out;
}

msg::DungeonEvent status(DungeonStatus what, std::vector<std::uint32_t> slots = {}, bool both = false)
{
    msg::DungeonEvent out;
    out.kind = DungeonEventKind::status;
    out.status = what;
    out.slots = std::move(slots);
    out.both = both;
    return out;
}

lfg::Update update(ChatPacket const& packet)
{
    return lfg::read_update(packet.body, packet.opcode == Opcode::SMSG_LFG_UPDATE_PARTY).value();
}

msg::DungeonCommand command(Opcode opcode, std::vector<std::uint8_t> const& body)
{
    auto const asked = dungeon_request(opcode, body);
    auto const* const out = std::get_if<msg::DungeonCommand>(&asked);
    BOOST_TEST_REQUIRE(out != nullptr);
    return *out;
}

constexpr auto player_update = Opcode::SMSG_LFG_UPDATE_PLAYER;
constexpr auto party_update = Opcode::SMSG_LFG_UPDATE_PARTY;

} // namespace

BOOST_AUTO_TEST_SUITE(dungeons)

BOOST_AUTO_TEST_CASE(only_the_client_that_has_it)
{
    for (auto const version : {Expansion::classic, Expansion::tbc})
    {
        VersionOf const scope{version};
        BOOST_TEST(dungeon_opcodes().empty()); // the same numbers are of other packets there
    }
    VersionOf const scope{Expansion::wotlk};
    BOOST_TEST(dungeon_opcodes().size() == 12U);
}

BOOST_AUTO_TEST_CASE(what_a_client_asks)
{
    VersionOf const scope{Expansion::wotlk};
    auto const join = command(Opcode::CMSG_LFG_JOIN, lfg::write_join({.roles = 0xF3, .dungeons = {random_80}, .needs = {0, 0, 0}, .comment = "x"}));
    BOOST_TEST((join.verb == DungeonVerb::join));
    BOOST_TEST(static_cast<int>(join.roles) == 3); // the bits there are
    BOOST_TEST(join.slots == (std::vector{random_80}));
    BOOST_TEST((dungeon_request(Opcode::CMSG_LFG_JOIN, lfg::write_join({.dungeons = std::vector<std::uint32_t>(201)})).index() == 0));
    BOOST_TEST((dungeon_request(Opcode::CMSG_LFG_JOIN, {}).index() == 0));
    BOOST_TEST((command(Opcode::CMSG_LFG_LEAVE, {}).verb == DungeonVerb::leave));
    BOOST_TEST((command(Opcode::CMSG_LFG_GET_STATUS, {}).verb == DungeonVerb::status));
    BOOST_TEST((command(Opcode::CMSG_LFG_GET_PLAYER_INFO, {}).verb == DungeonVerb::player_info));
    BOOST_TEST((command(Opcode::CMSG_LFG_GET_PARTY_INFO, {}).verb == DungeonVerb::party_info));
    auto const answer = command(Opcode::CMSG_LFG_PROPOSAL_RESULT, lfg::write_answer({.id = 77, .accept = 1}));
    BOOST_TEST((answer.verb == DungeonVerb::answer));
    BOOST_TEST(answer.proposal == 77U);
    BOOST_TEST(answer.accept);
    BOOST_TEST(static_cast<int>(command(Opcode::CMSG_LFG_SET_ROLES, {5}).roles) == 5);
    BOOST_TEST((command(Opcode::CMSG_LFG_BOOT_PLAYER_VOTE, {1}).verb == DungeonVerb::vote));
    BOOST_TEST(command(Opcode::CMSG_LFG_BOOT_PLAYER_VOTE, {1}).accept);
    BOOST_TEST((command(Opcode::CMSG_LFG_TELEPORT, {0}).verb == DungeonVerb::enter));
    BOOST_TEST((dungeon_request(Opcode::CMSG_SET_LFG_COMMENT, std::vector<std::uint8_t>{0}).index() == 0));
    // The raid browser: its window would wait for ever.
    auto const search = dungeon_request(Opcode::CMSG_LFG_SEARCH_JOIN, lfg::write_dungeon(0x020000C4));
    BOOST_TEST_REQUIRE(std::get_if<ChatPacket>(&search) != nullptr);
    BOOST_TEST(std::get<ChatPacket>(search).opcode == Opcode::SMSG_LFG_SEARCH_RESULTS);
}

// The client looks at one of the two packets, whichever it is in.
BOOST_AUTO_TEST_CASE(alone_or_in_a_group)
{
    VersionOf const scope{Expansion::wotlk};
    DungeonSession session;
    auto asked = status(DungeonStatus::asked, {random_80});
    asked.queued = true;
    auto packets = render(asked, false, session);
    BOOST_TEST_REQUIRE(opcodes(packets) == (std::vector{player_update}));
    BOOST_TEST(static_cast<int>(update(packets[0]).type) == 5);
    BOOST_TEST(static_cast<int>(update(packets[0]).queued) == 1);
    BOOST_TEST(session.waits());

    asked.queued = false; // the roles are asked first
    packets = render(asked, true, session);
    BOOST_TEST_REQUIRE(opcodes(packets) == (std::vector{party_update}));
    BOOST_TEST(static_cast<int>(update(packets[0]).joined) == 0);

    auto proposed = status(DungeonStatus::proposed, {random_80});
    proposed.proposed = true;
    packets = render(proposed, true, session);
    BOOST_TEST(static_cast<int>(update(packets[0]).type) == 13);
    BOOST_TEST(static_cast<int>(update(packets[0]).joined) == 1);
    BOOST_TEST(static_cast<int>(update(packets[0]).queued) == 0); // else the window closes

    // Its window closes as a success at type 10 alone; then nothing is left of either.
    packets = render(status(DungeonStatus::found), false, session);
    BOOST_TEST_REQUIRE(opcodes(packets) == (std::vector{player_update}));
    BOOST_TEST(packets[0].body == (std::vector<std::uint8_t>{10, 0}));
    BOOST_TEST(!session.waits());
    packets = render(status(DungeonStatus::left, {}, true), false, session);
    BOOST_TEST(opcodes(packets) == (std::vector{player_update, party_update}));
    BOOST_TEST(packets[1].body == (std::vector<std::uint8_t>{7, 0}));

    // Asked where it is: said of the one, nothing of the other.
    auto now = status(DungeonStatus::now, {random_80}, true);
    now.queued = true;
    packets = render(now, true, session);
    BOOST_TEST(packets[0].body == (std::vector<std::uint8_t>{14, 0}));
    BOOST_TEST(static_cast<int>(update(packets[1]).queued) == 1);

    std::vector<int> types;
    for (auto const one : {DungeonStatus::join_failed, DungeonStatus::check_aborted, DungeonStatus::declined, DungeonStatus::no_answer, DungeonStatus::waits,
             DungeonStatus::member_offline})
        types.push_back(update(render(status(one), true, session).at(0)).type);
    BOOST_TEST(types == (std::vector{6, 4, 8, 9, 12, 15}));
}

BOOST_AUTO_TEST_CASE(what_became_of_its_request)
{
    VersionOf const scope{Expansion::wotlk};
    DungeonSession session;
    msg::DungeonEvent event;
    event.kind = DungeonEventKind::join;
    auto const said = [&](DungeonJoin join) {
        event.join = join;
        return render(event, false, session).at(0);
    };
    for (auto const& [join, number] : {std::pair{DungeonJoin::ok, 0U}, std::pair{DungeonJoin::check_failed, 1U}, std::pair{DungeonJoin::player_closed, 5U},
             std::pair{DungeonJoin::party_closed, 6U}, std::pair{DungeonJoin::mixed, 7U}, std::pair{DungeonJoin::member_away, 9U}, std::pair{DungeonJoin::no_such_dungeon, 11U},
             std::pair{DungeonJoin::too_many, 16U}, std::pair{DungeonJoin::in_battle, 17U}, std::pair{DungeonJoin::no_role, 18U}})
    {
        auto const packet = said(join);
        BOOST_TEST_REQUIRE(packet.opcode == Opcode::SMSG_LFG_JOIN_RESULT);
        BOOST_TEST(lfg::read_join_answer(packet.body)->result == number);
    }
    event.closed = {{.character = 7, .dungeons = {{random_80, 2}}}};
    BOOST_TEST(lfg::read_join_answer(said(DungeonJoin::party_closed).body)->closed.at(0).guid == 7U);
    BOOST_TEST(said(DungeonJoin::not_leader).opcode == Opcode::SMSG_PARTY_COMMAND_RESULT);
    for (auto const join : {DungeonJoin::raids, DungeonJoin::no_data, DungeonJoin::unavailable})
        BOOST_TEST(said(join).opcode == Opcode::SMSG_NOTIFICATION);
}

BOOST_AUTO_TEST_CASE(everything_else)
{
    VersionOf const scope{Expansion::wotlk};
    DungeonSession session;
    msg::DungeonEvent event;
    auto const shown = [&](DungeonEventKind kind) {
        event.kind = kind;
        return render(event, true, session);
    };
    BOOST_TEST(shown(DungeonEventKind::check).empty()); // nobody in it: the client would crash
    event.check = msg::DungeonCheck::refused;
    event.slots = {random_80};
    event.members = {{.character = 5, .answered = true, .roles = 4, .level = 75}};
    auto const check = lfg::read_role_check(shown(DungeonEventKind::check).at(0).body);
    BOOST_TEST(check->state == 6U);
    BOOST_TEST(check->members.at(0).guid == 5U);
    BOOST_TEST(lfg::read_role_chosen(shown(DungeonEventKind::chosen).at(0).body)->roles == 4U);

    event.waits.dungeon = 261;
    event.waits.mine = 30;
    auto const times = lfg::read_queue_times(shown(DungeonEventKind::waits).at(0).body);
    BOOST_TEST(times->mine == 30);
    BOOST_TEST(times->tank == -1);

    event.proposal.id = 9;
    event.proposal.state = msg::DungeonProposalState::accepted;
    event.proposal.players = {{.roles = 3, .self = true, .in_dungeon = false, .same_group = true, .answered = true, .accepted = true}};
    auto const proposal = lfg::read_proposal(shown(DungeonEventKind::proposal).at(0).body);
    BOOST_TEST(static_cast<int>(proposal->state) == 2);
    BOOST_TEST(static_cast<int>(proposal->players.at(0).same_group) == 1);
    BOOST_TEST(static_cast<int>(proposal->players.at(0).in_dungeon) == 0);

    event.vote = {.going_on = true, .voted = true, .agrees = false, .victim = 4, .votes = 2, .agree = 1, .seconds = 30, .needed = 3, .reason = "why"};
    BOOST_TEST(lfg::read_boot_vote(shown(DungeonEventKind::vote).at(0).body)->reason == "why");
    event.closed = {{.character = 5, .dungeons = {{random_80, 3}}}};
    auto const info = lfg::read_player_info(shown(DungeonEventKind::player_info).at(0).body);
    BOOST_TEST(info->random.size() == 1U);
    BOOST_TEST(info->closed.at(0).why == 3U);
    BOOST_TEST(lfg::read_party_info(shown(DungeonEventKind::party_info).at(0).body)->at(0).guid == 5U);
    BOOST_TEST(shown(DungeonEventKind::look_again).at(0).opcode == Opcode::SMSG_LFG_OFFER_CONTINUE);
    BOOST_TEST(shown(DungeonEventKind::notice).at(0).opcode == Opcode::SMSG_NOTIFICATION);
}

BOOST_AUTO_TEST_CASE(without_the_social_service)
{
    VersionOf const scope{Expansion::wotlk};
    auto const said = [](DungeonVerb verb) {
        msg::DungeonCommand asked;
        asked.verb = verb;
        return opcodes(unanswered(asked, false));
    };
    BOOST_TEST(said(DungeonVerb::join) == (std::vector{Opcode::SMSG_NOTIFICATION, player_update}));
    BOOST_TEST(said(DungeonVerb::status) == (std::vector{player_update, party_update}));
    BOOST_TEST(said(DungeonVerb::player_info) == (std::vector{Opcode::SMSG_LFG_PLAYER_INFO}));
    BOOST_TEST(said(DungeonVerb::answer).empty());

    DungeonSession session;
    BOOST_TEST(forgotten(session, false).empty());
    (void)render(status(DungeonStatus::waits, {random_80}), false, session);
    BOOST_TEST(opcodes(forgotten(session, false)) == (std::vector{player_update, party_update}));
    BOOST_TEST(forgotten(session, false).empty());
}

BOOST_AUTO_TEST_CASE(not_too_much_at_once)
{
    DungeonSession session;
    auto const now = DungeonSession::Clock::now();
    int taken = 0;
    for (int i = 0; i < 50; ++i)
        taken += session.take(now) ? 1 : 0;
    BOOST_TEST(taken == 10);
    BOOST_TEST(session.take(now + 1s));
}

BOOST_AUTO_TEST_SUITE_END()
