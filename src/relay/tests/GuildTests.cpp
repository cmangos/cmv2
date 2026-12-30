// SPDX-License-Identifier: MIT
// Guilds, translated: what each client asks, and what it is shown of what happens to its guild.
#include "relay/Guilds.h"

#include "game/client/Version.h"
#include "game/client/packets/Guild.h"

#include <cm/bytes/Writer.h>

#include <boost/test/unit_test.hpp>

#include <array>

using namespace cm;
using namespace cm::relay;
using namespace std::chrono_literals;
namespace msg = link::msg;
using client::GuildNews;
using client::Opcode;
using client::VersionOf;
using link::Expansion;
using msg::GuildCode;
using msg::GuildEventKind;
using msg::GuildVerb;

BOOST_TEST_DONT_PRINT_LOG_VALUE(cm::client::Opcode)

namespace
{

constexpr std::array versions{Expansion::classic, Expansion::tbc, Expansion::wotlk};
constexpr std::uint32_t anna = 1;
constexpr std::uint32_t bella = 2;

msg::GuildEvent event(GuildEventKind kind)
{
    msg::GuildEvent out;
    out.kind = kind;
    out.guild = 11;
    out.actor = {anna, "Anna"};
    out.target = {bella, "Bella"};
    return out;
}

client::GuildEventRead only_news(std::vector<ChatPacket> const& packets)
{
    BOOST_TEST_REQUIRE(packets.size() == 1u);
    return client::read_guild_event(packets[0].body).value();
}

std::vector<std::uint8_t> bytes_of(auto write)
{
    bytes::Writer w{32};
    write(w);
    return std::move(w).take();
}

msg::GuildCommand command_of(Opcode opcode, std::vector<std::uint8_t> const& body)
{
    auto const asked = guild_request(opcode, body);
    BOOST_TEST_REQUIRE(std::holds_alternative<msg::GuildCommand>(asked));
    return std::get<msg::GuildCommand>(asked);
}

} // namespace

BOOST_AUTO_TEST_SUITE(guilds)

BOOST_AUTO_TEST_CASE(the_rights_of_a_rank_go_and_come_back)
{
    // Those of the bank have no place in the clients' numbers here.
    auto const known = msg::guild_right::all & ~(msg::guild_right::bank_withdraw_money | msg::guild_right::bank_repair);
    for (auto const version : versions)
    {
        VersionOf const scope{version};
        for (std::uint32_t bit = 1; bit <= msg::guild_right::all; bit <<= 1U)
            BOOST_TEST(link_rights(client_rights(bit)) == (bit & known));
        BOOST_TEST(client_rights(msg::guild_right::promote) == 0x80u);
        // With it, in 3.3.5a, the events of the guild in the calendar.
        BOOST_TEST(client_rights(msg::guild_right::edit_info) == (version == Expansion::wotlk ? 0x110000u : 0x10000u));
        BOOST_TEST(link_rights(0xFFFFFFFF) == known);
    }
}

BOOST_AUTO_TEST_CASE(what_a_client_asks)
{
    for (auto const version : versions)
    {
        VersionOf const scope{version};
        BOOST_TEST(command_of(Opcode::CMSG_GUILD_INVITE, bytes_of([](auto& w) { w.cstring("Bella"); })).target == "Bella");
        BOOST_TEST(command_of(Opcode::CMSG_GUILD_MOTD, {}).text.empty()); // 1.12.1 takes the message of the day away so
        auto const note = command_of(Opcode::CMSG_GUILD_SET_OFFICER_NOTE, bytes_of([](auto& w) { w.cstring("Bella"); w.cstring("late"); }));
        BOOST_TEST((note.verb == GuildVerb::officer_note));
        BOOST_TEST(note.text == "late");
        auto const rank = command_of(Opcode::CMSG_GUILD_RANK, bytes_of([&](auto& w) {
            w.u32(3);
            w.u32(0x93);
            w.cstring("Elder");
            for (int i = 0; version != Expansion::classic && i < 13; ++i)
                w.u32(0);
        }));
        BOOST_TEST(rank.rank == 3);
        BOOST_TEST(rank.rights == (msg::guild_right::member | msg::guild_right::invite | msg::guild_right::promote));
        BOOST_TEST(rank.text == "Elder");
        BOOST_TEST(command_of(Opcode::CMSG_GUILD_QUERY, bytes_of([](auto& w) { w.u32(11); })).guild == 11u);
        BOOST_TEST(std::holds_alternative<std::monostate>(guild_request(Opcode::CMSG_GUILD_QUERY, bytes_of([](auto& w) { w.u32(0); }))));
    }
    VersionOf const scope{Expansion::tbc}; // answered here: there is no bank
    BOOST_TEST(std::holds_alternative<ChatPacket>(guild_request(Opcode::MSG_GUILD_BANK_MONEY_WITHDRAWN, {})));
}

BOOST_AUTO_TEST_CASE(what_happens_to_its_guild)
{
    for (auto const version : versions)
    {
        BOOST_TEST_CONTEXT(link::to_string(version))
        {
            VersionOf const scope{version};
            GuildSession session;
            auto promoted = event(GuildEventKind::promoted);
            promoted.name = "Officer";
            auto const told = only_news(render(promoted, anna, session));
            BOOST_TEST((told.news == GuildNews::promoted));
            BOOST_TEST((told.strings == std::vector<std::string>{"Anna", "Bella", "Officer"}));
            // Who is put out comes first there.
            BOOST_TEST((only_news(render(event(GuildEventKind::removed), anna, session)).strings == std::vector<std::string>{"Bella", "Anna"}));
            BOOST_TEST(render(event(GuildEventKind::left), bella, session).empty()); // it is told that it quit
            BOOST_TEST((only_news(render(event(GuildEventKind::left), anna, session)).news == GuildNews::left));
            BOOST_TEST(only_news(render(event(GuildEventKind::signed_on), anna, session)).who == bella);

            auto ranks = event(GuildEventKind::ranks_changed);
            ranks.count = 5;
            BOOST_TEST((only_news(render(ranks, anna, session)).news == GuildNews::roster_changed));
            ranks.ranks = {{0, 0, "Master"}, {1, 0, "Officer"}};
            auto const named = render(ranks, anna, session);
            BOOST_TEST_REQUIRE(named.size() == 3u);
            BOOST_TEST((client::read_guild_event(named[1].body)->strings == std::vector<std::string>{"1", "Officer", "5"}));

            auto roster = event(GuildEventKind::roster);
            roster.text = "Hi";
            roster.info = "Us";
            roster.ranks = {{0, msg::guild_right::all, "Master"}};
            msg::GuildRosterEntry away;
            away.character = bella;
            away.name = "Bella";
            away.offline_s = 129'600;
            roster.roster = {away};
            auto const shown = render(roster, anna, session);
            BOOST_TEST_REQUIRE(shown.size() == 1u);
            auto const read = client::read_guild_roster(shown[0].body).value();
            BOOST_TEST(read.info == "Us");
            BOOST_TEST(read.members.at(0).days_away == 1.5F);
        }
    }
}

BOOST_AUTO_TEST_CASE(a_refusal_is_said)
{
    for (auto const version : versions)
    {
        VersionOf const scope{version};
        GuildSession session;
        for (std::uint8_t code = 1; code <= static_cast<std::uint8_t>(GuildCode::ignoring_you); ++code)
        {
            auto refused = event(GuildEventKind::result);
            refused.code = static_cast<GuildCode>(code);
            refused.verb = GuildVerb::invite;
            BOOST_TEST(render(refused, anna, session).size() == 1u);
            refused.verb = GuildVerb::roster;
            BOOST_TEST(render(refused, anna, session).empty());
        }
    }
}

// In its log, a line of nobody would keep the client waiting for a name.
BOOST_AUTO_TEST_CASE(its_log)
{
    VersionOf const scope{Expansion::wotlk};
    GuildSession session;
    auto log = event(GuildEventKind::event_log);
    log.log = {{.kind = msg::GuildLogKind::invited, .actor = 0, .target = bella, .rank = 0, .at = 1000},
        {.kind = msg::GuildLogKind::joined, .actor = 0, .target = bella, .rank = 0, .at = 1000}};
    auto const packets = render(log, anna, session, std::chrono::system_clock::time_point{1060s});
    BOOST_TEST_REQUIRE(packets.size() == 1u);
    std::vector<client::GuildLogRow> const rows{{.what = client::GuildLogLine::joined, .who = bella, .to_whom = 0, .rank = 0, .seconds_ago = 60}};
    BOOST_TEST(packets[0].body == client::write_guild_log(rows), boost::test_tools::per_element());
}

BOOST_AUTO_TEST_CASE(a_guild_it_waits_to_know_is_asked_again)
{
    VersionOf const scope{Expansion::tbc};
    GuildSession session;
    auto const now = GuildSession::Clock::now();
    session.asked(11, now);
    BOOST_TEST(session.take_waited(now + 1s).empty());
    BOOST_TEST((session.take_waited(now + 3s) == std::vector<std::uint32_t>{11}));
    BOOST_TEST(session.take_waited(now + 4s).empty());
    (void)render(event(GuildEventKind::query), anna, session);
    BOOST_TEST(session.take_waited(now + 1min).empty());
}

BOOST_AUTO_TEST_SUITE_END()
