// SPDX-License-Identifier: MIT
// Groups, translated: what each client asks, and what it is shown of what happens to its group.
#include "relay/Groups.h"

#include "game/client/Version.h"
#include "game/client/packets/Group.h"

#include <cm/bytes/Writer.h>

#include <boost/test/unit_test.hpp>

#include <algorithm>

using namespace cm;
using namespace cm::relay;
namespace msg = link::msg;
using client::Opcode;
using client::VersionOf;
using link::Expansion;
using msg::GroupCode;
using msg::GroupEventKind;
using msg::GroupVerb;

BOOST_TEST_DONT_PRINT_LOG_VALUE(cm::client::Opcode)
BOOST_TEST_DONT_PRINT_LOG_VALUE(cm::link::msg::GroupVerb)

namespace
{

constexpr std::array versions{Expansion::classic, Expansion::tbc, Expansion::wotlk};
constexpr std::uint32_t anna = 1;
constexpr std::uint32_t bella = 2;

msg::GroupEvent event(GroupEventKind kind)
{
    msg::GroupEvent out;
    out.kind = kind;
    return out;
}

msg::GroupEvent list(bool raid = false)
{
    auto out = event(GroupEventKind::list);
    out.group.group = 7;
    out.group.raid = raid;
    out.group.leader = anna;
    out.group.members = {{anna, "Anna", true, 0, 0}, {bella, "Bella", true, 0, 0}};
    return out;
}

std::vector<Opcode> opcodes(std::vector<ChatPacket> const& packets)
{
    std::vector<Opcode> out;
    for (auto const& one : packets)
        out.push_back(one.opcode);
    return out;
}

std::vector<std::uint8_t> bytes_of(auto write)
{
    bytes::Writer w{32};
    write(w);
    return std::move(w).take();
}

} // namespace

BOOST_AUTO_TEST_SUITE(groups)

BOOST_AUTO_TEST_CASE(what_a_client_asks)
{
    GroupSession session;
    {
        VersionOf const scope{Expansion::classic};
        (void)render(list(true), anna, session);
        auto const named = bytes_of([](auto& w) { w.cstring("Bella"); });
        auto const invite = group_request(Opcode::CMSG_GROUP_INVITE, named, session);
        BOOST_TEST_REQUIRE(invite.has_value());
        BOOST_TEST((invite->verb == GroupVerb::invite));
        BOOST_TEST(invite->target == "Bella");
        BOOST_TEST((group_request(Opcode::CMSG_GROUP_UNINVITE, named, session)->verb == GroupVerb::uninvite));
        // Two names: the numbers of its last list.
        auto const swap = group_request(Opcode::CMSG_GROUP_SWAP_SUB_GROUP, bytes_of([](auto& w) { w.cstring("bella"); w.cstring("Anna"); }), session);
        BOOST_TEST_REQUIRE(swap.has_value());
        BOOST_TEST(swap->guid == bella);
        BOOST_TEST(swap->other == anna);
        BOOST_TEST((group_request(Opcode::CMSG_GROUP_DISBAND, {}, session)->verb == GroupVerb::leave));
        auto const loot = [&](std::uint32_t method, std::uint64_t looter, std::uint32_t threshold) {
            return group_request(Opcode::CMSG_LOOT_METHOD, bytes_of([&](auto& w) { w.u32(method); w.u64(looter); w.u32(threshold); }), session);
        };
        BOOST_TEST(loot(2, bella, 3)->looter == bella);
        BOOST_TEST(loot(3, bella, 3)->looter == 0u); // no master there
        BOOST_TEST(!loot(5, 0, 3));
        BOOST_TEST(!loot(3, 0, 256 + 2));
    }
    VersionOf const scope{Expansion::wotlk};
    // The number of a creature is nobody's.
    BOOST_TEST(!group_request(Opcode::CMSG_GROUP_SET_LEADER, bytes_of([](auto& w) { w.u64(0xF130000000000001ULL); }), session));
    auto const role = group_request(Opcode::MSG_PARTY_ASSIGNMENT, bytes_of([](auto& w) { w.u8(1); w.u8(1); w.u64(bella); }), session);
    BOOST_TEST_REQUIRE(role.has_value());
    BOOST_TEST((role->verb == GroupVerb::set_role));
    BOOST_TEST(role->role == msg::group_member::main_assist);
    BOOST_TEST(group_request(Opcode::MSG_RAID_TARGET_UPDATE, bytes_of([](auto& w) { w.u8(0xFF); }), session)->icon == msg::raid_icon_list);
    BOOST_TEST((group_request(Opcode::MSG_RAID_READY_CHECK, {}, session)->verb == GroupVerb::ready_check));
    auto const answer = group_request(Opcode::MSG_RAID_READY_CHECK, bytes_of([](auto& w) { w.u8(0); }), session);
    BOOST_TEST((answer->verb == GroupVerb::ready_check_answer));
    BOOST_TEST(!answer->on);
    BOOST_TEST(!group_request(Opcode::MSG_RAID_READY_CHECK_FINISHED, {}, session)); // ours counts
}

BOOST_AUTO_TEST_CASE(what_happens_to_its_group)
{
    for (auto const version : versions)
    {
        BOOST_TEST_CONTEXT(link::to_string(version))
        {
            VersionOf const scope{version};
            GroupSession session;
            auto invited = event(GroupEventKind::invited);
            invited.actor = {anna, "Anna"};
            auto const asked = render(invited, bella, session);
            BOOST_TEST(opcodes(asked) == std::vector{Opcode::SMSG_GROUP_INVITE});
            invited.code = GroupCode::already_in_group; // the social service says it in 3.3.5a only: another byte there, and no question
            if (version == Expansion::wotlk)
            {
                BOOST_TEST(asked[0].body[0] == 1u);
                BOOST_TEST(render(invited, bella, session).at(0).body[0] == 0u);
            }

            auto const packets = render(list(), bella, session);
            BOOST_TEST_REQUIRE(opcodes(packets) == std::vector{Opcode::SMSG_GROUP_LIST});
            auto const read = client::read_group_list(packets[0].body).value();
            BOOST_TEST_REQUIRE(read.list.members.size() == 1u);
            BOOST_TEST(read.list.members[0].guid == anna);
            BOOST_TEST(session.grouped());

            // Put out: said so, and an empty list, for a raid's stays without it.
            auto left = event(GroupEventKind::left);
            left.actor = {anna, "Anna"};
            auto const out = render(left, bella, session);
            BOOST_TEST((opcodes(out) == std::vector{Opcode::SMSG_GROUP_UNINVITE, Opcode::SMSG_GROUP_LIST}));
            BOOST_TEST(client::read_group_list(out[1].body)->list.members.empty());
            BOOST_TEST(!session.grouped());

            // Left by itself.
            (void)render(list(), bella, session);
            left.actor = {};
            BOOST_TEST((opcodes(render(left, bella, session)) == std::vector{Opcode::SMSG_PARTY_COMMAND_RESULT, Opcode::SMSG_GROUP_LIST}));

            // The social service came back, and there is no group any more; one that had none hears nothing.
            (void)render(list(), bella, session);
            BOOST_TEST(opcodes(render(event(GroupEventKind::list), bella, session)) == std::vector{Opcode::SMSG_GROUP_LIST});
            BOOST_TEST(render(event(GroupEventKind::list), bella, session).empty());
        }
    }
}

BOOST_AUTO_TEST_CASE(a_ready_check_in_each_version)
{
    GroupSession session;
    auto check = event(GroupEventKind::ready_check);
    check.actor = {anna, "Anna"};
    auto answer = event(GroupEventKind::ready_check_answer);
    answer.target = {bella, "Bella"};
    answer.ready = true;
    {
        VersionOf const scope{Expansion::classic};
        BOOST_TEST(render(check, anna, session).empty()); // its leader would take it for an answer
        BOOST_TEST(opcodes(render(check, bella, session)) == std::vector{Opcode::MSG_RAID_READY_CHECK});
        BOOST_TEST(opcodes(render(answer, anna, session)) == std::vector{Opcode::MSG_RAID_READY_CHECK});
        BOOST_TEST(render(event(GroupEventKind::ready_check_finished), anna, session).empty());
    }
    for (auto const version : {Expansion::tbc, Expansion::wotlk})
    {
        VersionOf const scope{version};
        BOOST_TEST(opcodes(render(check, anna, session)) == std::vector{Opcode::MSG_RAID_READY_CHECK});
        BOOST_TEST(opcodes(render(answer, anna, session)) == std::vector{Opcode::MSG_RAID_READY_CHECK_CONFIRM});
        BOOST_TEST(opcodes(render(event(GroupEventKind::ready_check_finished), anna, session)) == std::vector{Opcode::MSG_RAID_READY_CHECK_FINISHED});
    }
}

// Whatever comes of what a player asked, it is told; what its client asks by itself is not worth a line.
BOOST_AUTO_TEST_CASE(a_refusal_is_said)
{
    for (auto const version : versions)
    {
        VersionOf const scope{version};
        GroupSession session;
        for (std::uint8_t code = 1; code <= static_cast<std::uint8_t>(GroupCode::unavailable); ++code)
        {
            auto refused = event(GroupEventKind::result);
            refused.code = static_cast<GroupCode>(code);
            refused.verb = GroupVerb::invite;
            refused.name = "Bella";
            BOOST_TEST(render(refused, anna, session).size() == 1u);
        }
        msg::GroupCommand command;
        command.verb = GroupVerb::invite;
        BOOST_TEST(unanswered(command).has_value());
        command.verb = GroupVerb::member_stats;
        BOOST_TEST(!unanswered(command));
    }
}

// What changed goes on top of what the client knows; the answer to its question replaces it. Away, dead, or offline: in both.
BOOST_AUTO_TEST_CASE(how_a_member_is)
{
    for (auto const version : versions)
    {
        VersionOf const scope{version};
        GroupSession session;
        auto stats = event(GroupEventKind::stats);
        stats.target = {bella, "Bella"};
        stats.stats.mask = msg::member_stat::status;
        stats.stats.status = msg::member_status::online | msg::member_status::ghost | msg::member_status::afk;
        auto const line = [&](bool full) {
            stats.full = full;
            auto const packets = render(stats, anna, session);
            BOOST_REQUIRE(packets.size() == 1u);
            BOOST_TEST(packets[0].opcode == (full ? Opcode::SMSG_PARTY_MEMBER_STATS_FULL : Opcode::SMSG_PARTY_MEMBER_STATS));
            return packets[0].body;
        };
        std::vector<std::uint8_t> wanted{1, 2, 1, 0, 0, 0, 0x49};
        if (version != Expansion::classic)
            wanted.push_back(0);
        BOOST_TEST(line(false) == wanted);
        if (version == Expansion::wotlk)
            wanted.insert(wanted.begin(), 0);
        BOOST_TEST(line(true) == wanted);
    }
}

BOOST_AUTO_TEST_CASE(who_leads_a_party_is_marked_in_3_3_5a)
{
    msg::ChatEvent said;
    said.type = msg::ChatEventType::party_leader;
    said.sender = {anna, "Anna", false, false, false};
    said.text = "Follow me";
    for (auto const version : versions)
    {
        VersionOf const scope{version};
        auto const packet = render(said);
        BOOST_TEST_REQUIRE(packet.has_value());
        BOOST_TEST_REQUIRE(packet->has_value());
        auto const line = client::read_chat_line((*packet)->opcode, (*packet)->body);
        BOOST_TEST_REQUIRE(line.has_value());
        BOOST_TEST((line->type == (version == Expansion::wotlk ? client::ChatType::CHAT_MSG_PARTY_LEADER : client::ChatType::CHAT_MSG_PARTY)));
    }
    BOOST_TEST((social_type(client::ChatType::CHAT_MSG_PARTY_LEADER) == msg::ChatType::party));
}

BOOST_AUTO_TEST_CASE(it_asks_so_much_and_no_more)
{
    GroupSession session;
    auto const now = GroupSession::Clock::now();
    auto const taken = [&](Opcode opcode, auto at) {
        int count = 0;
        for (int i = 0; i < 200; ++i)
            count += session.take(opcode, at) ? 1 : 0;
        return count;
    };
    BOOST_TEST(taken(Opcode::CMSG_GROUP_INVITE, now) == 20);
    BOOST_TEST(taken(Opcode::CMSG_REQUEST_PARTY_MEMBER_STATS, now) == 100); // a whole raid at once
    BOOST_TEST(taken(Opcode::CMSG_GROUP_INVITE, now + std::chrono::seconds{1}) == 20);
}

BOOST_AUTO_TEST_SUITE_END()
