// SPDX-License-Identifier: MIT
// The calendar, translated: what a client of 3.3.5a asks, and what it is shown. Its window waits for each answer.
#include "relay/Calendar.h"

#include "game/client/Version.h"
#include "game/client/packets/Calendar.h"

#include <boost/test/unit_test.hpp>

using namespace cm;
using namespace cm::relay;
namespace msg = link::msg;
namespace cal = client::calendar;
using client::Opcode;
using client::VersionOf;
using link::Expansion;
using Kind = msg::CalendarNewsKind;
using Verb = msg::CalendarVerb;
using namespace std::chrono_literals;

BOOST_TEST_DONT_PRINT_LOG_VALUE(cm::client::Opcode)
BOOST_TEST_DONT_PRINT_LOG_VALUE(cm::link::msg::CalendarVerb)

namespace
{

constexpr std::uint32_t me = 7;
constexpr std::uint32_t other = 8;

msg::CalendarRequest request(Opcode opcode, cal::Asked const& asked)
{
    auto const read = calendar_request(opcode, cal::write_asked(opcode, asked), 1234);
    auto const* const out = std::get_if<msg::CalendarCommand>(&read);
    BOOST_TEST_REQUIRE(out != nullptr);
    BOOST_TEST(out->request.now == 1234U);
    BOOST_TEST(link::encode(*out).has_value());
    return out->request;
}

std::uint32_t refused(Opcode opcode, std::vector<std::uint8_t> const& body)
{
    auto const read = calendar_request(opcode, body, 1);
    auto const* const out = std::get_if<ChatPacket>(&read);
    BOOST_TEST_REQUIRE(out != nullptr);
    BOOST_TEST_REQUIRE(out->opcode == Opcode::SMSG_CALENDAR_COMMAND_RESULT);
    return cal::read<cal::Result>(out->body).value().error;
}

msg::CalendarEvent event(Kind kind, bool answer = false, std::uint32_t guest = other)
{
    msg::CalendarEvent out;
    out.news.kind = kind;
    out.news.answer = answer;
    out.news.entries.push_back({.id = 5, .creator = me, .title = "Raid", .time = 99, .flags = msg::calendar_flag::guild, .guild = 3});
    out.news.guests.push_back({.invite = 9, .event = 5, .character = guest, .level = 80, .status = msg::GuestStatus::signed_up, .of_the_guild = true, .answered_at = 77});
    return out;
}

template <class Told>
Told shown(msg::CalendarEvent const& of, Opcode opcode)
{
    auto const packets = render(of, me, std::chrono::system_clock::now());
    BOOST_TEST_REQUIRE(packets.size() == 1U);
    BOOST_TEST_REQUIRE(packets[0].opcode == opcode);
    return cal::read<Told>(packets[0].body).value();
}

} // namespace

BOOST_AUTO_TEST_SUITE(the_calendar)

BOOST_AUTO_TEST_CASE(only_the_client_that_has_it)
{
    for (auto const version : {Expansion::classic, Expansion::tbc})
    {
        VersionOf const scope{version};
        BOOST_TEST(calendar_opcodes().empty());
    }
    VersionOf const scope{Expansion::wotlk};
    BOOST_TEST(calendar_opcodes().size() == 16U);
    for (auto const opcode : calendar_opcodes())
        BOOST_TEST(client::wire(opcode).has_value());
}

BOOST_AUTO_TEST_CASE(what_a_client_asks)
{
    VersionOf const scope{Expansion::wotlk};
    BOOST_TEST(request(Opcode::CMSG_CALENDAR_GET_CALENDAR, {}).verb == Verb::list);
    BOOST_TEST(request(Opcode::CMSG_CALENDAR_GET_NUM_PENDING, {}).verb == Verb::pending);
    BOOST_TEST(request(Opcode::CMSG_CALENDAR_GET_EVENT, {.event = 5}).event == 5U);
    BOOST_TEST(request(Opcode::CMSG_CALENDAR_GET_EVENT, {.event = 0x100000005}).event == 0U); // none of ours
    auto const add = request(Opcode::CMSG_CALENDAR_ADD_EVENT, {.title = "Raid", .text = "Now", .type = 9, .repeat = 9, .time = 3, .flags = 1,
                                                                  .guests = {{.guid = 8, .rank = 2}, {.guid = 0}, {.guid = 0xF130000000000001}}});
    BOOST_TEST(add.verb == Verb::add);
    BOOST_TEST(add.entry.title == "Raid");
    BOOST_TEST(static_cast<int>(add.entry.type) == 4);
    BOOST_TEST(static_cast<int>(add.entry.repeat) == 0);
    BOOST_TEST_REQUIRE(add.guests.size() == 1U);
    BOOST_TEST((add.guests[0].rank == msg::GuestRank::moderator)); // nobody comes as another's creator
    BOOST_TEST(request(Opcode::CMSG_CALENDAR_ADD_EVENT, {.title = "a\xFF"}).entry.title == "a?");
    BOOST_TEST(request(Opcode::CMSG_CALENDAR_REMOVE_EVENT, {.event = 5}).verb == Verb::remove);
    auto const invite = request(Opcode::CMSG_CALENDAR_EVENT_INVITE, {.event = 5, .name = "Bob", .not_there = 1, .of_a_guild = 1});
    BOOST_TEST(invite.event == 0U); // it is being written
    BOOST_TEST(invite.entry.flags == msg::calendar_flag::guild);
    BOOST_TEST(request(Opcode::CMSG_CALENDAR_EVENT_INVITE, {.event = 5, .name = "Bob"}).event == 5U);
    BOOST_TEST((request(Opcode::CMSG_CALENDAR_EVENT_RSVP, {.event = 5, .value = 2}).status == msg::GuestStatus::declined));
    BOOST_TEST((request(Opcode::CMSG_CALENDAR_EVENT_SIGNUP, {.event = 5, .value = 1}).status == msg::GuestStatus::tentative));
    BOOST_TEST((request(Opcode::CMSG_CALENDAR_EVENT_SIGNUP, {.event = 5}).status == msg::GuestStatus::signed_up));
    BOOST_TEST(request(Opcode::CMSG_CALENDAR_EVENT_REMOVE_INVITE, {.event = 5, .invite = 9}).invite == 9U);
    BOOST_TEST((request(Opcode::CMSG_CALENDAR_EVENT_MODERATOR_STATUS, {.event = 5, .invite = 9, .value = 1}).rank == msg::GuestRank::moderator));
    BOOST_TEST(request(Opcode::CMSG_CALENDAR_GUILD_FILTER, {.level_from = 1, .level_to = 80, .lowest_rank = 9}).rank_index == 9U);
}

// Whatever comes, there is an answer, and its error is one that ends the wait of the window.
BOOST_AUTO_TEST_CASE(what_makes_no_sense_is_answered)
{
    VersionOf const scope{Expansion::wotlk};
    for (auto const opcode : calendar_opcodes())
        BOOST_TEST(refused(opcode, {1, 2, 3}) == 8U);
    BOOST_TEST(refused(Opcode::CMSG_CALENDAR_EVENT_RSVP, cal::write_asked(Opcode::CMSG_CALENDAR_EVENT_RSVP, {.event = 5, .value = 10})) == 5U);
    BOOST_TEST(refused(Opcode::CMSG_CALENDAR_EVENT_MODERATOR_STATUS, cal::write_asked(Opcode::CMSG_CALENDAR_EVENT_MODERATOR_STATUS, {.event = 5, .value = 3})) == 5U);
    BOOST_TEST(refused(Opcode::CMSG_CALENDAR_EVENT_INVITE, cal::write_asked(Opcode::CMSG_CALENDAR_EVENT_INVITE, {.name = "Bob"})) == 6U);
    BOOST_TEST(refused(Opcode::CMSG_CALENDAR_ADD_EVENT, cal::write_asked(Opcode::CMSG_CALENDAR_ADD_EVENT, {.title = "x", .guests = std::vector<cal::Guest>(101)})) == 14U);
    auto const arena = calendar_request(Opcode::CMSG_CALENDAR_ARENA_TEAM, cal::write_asked(Opcode::CMSG_CALENDAR_ARENA_TEAM, {.value = 1}), 1);
    BOOST_TEST(std::get<ChatPacket>(arena).opcode == Opcode::SMSG_CALENDAR_CLEAR_PENDING_ACTION);
    msg::CalendarEvent failed;
    failed.news.kind = Kind::error;
    for (int one = 0; one <= static_cast<int>(msg::CalendarError::invalid_sign_up); ++one)
    {
        failed.news.error = static_cast<msg::CalendarError>(one);
        auto const number = shown<cal::Result>(failed, Opcode::SMSG_CALENDAR_COMMAND_RESULT).error;
        // Those for which the client has no words: it would wait for ever.
        BOOST_TEST((number > 0 && number <= 40 && number != 15 && number != 18 && number != 23 && (number < 30 || number > 35)), one);
    }
    failed.news.error = msg::CalendarError::already_invited;
    failed.news.name = "Bob";
    BOOST_TEST(shown<cal::Result>(failed, Opcode::SMSG_CALENDAR_COMMAND_RESULT).name == "Bob");
}

BOOST_AUTO_TEST_CASE(what_ends_its_wait)
{
    VersionOf const scope{Expansion::wotlk};
    for (bool const answer : {false, true})
    {
        BOOST_TEST((shown<cal::Invited>(event(Kind::invited, answer), Opcode::SMSG_CALENDAR_EVENT_INVITE).answers != 0) == answer);
        BOOST_TEST((shown<cal::Uninvited>(event(Kind::uninvited, answer), Opcode::SMSG_CALENDAR_EVENT_INVITE_REMOVED).answers != 0) == answer);
        BOOST_TEST((shown<cal::StatusNow>(event(Kind::status, answer), Opcode::SMSG_CALENDAR_EVENT_STATUS).answers != 0) == answer);
        BOOST_TEST((shown<cal::RankNow>(event(Kind::rank, answer), Opcode::SMSG_CALENDAR_EVENT_MODERATOR_STATUS_ALERT).answers != 0) == answer);
        BOOST_TEST((shown<cal::Changed>(event(Kind::changed, answer), Opcode::SMSG_CALENDAR_EVENT_UPDATED_ALERT).answers != 0) == answer);
        BOOST_TEST((shown<cal::Removed>(event(Kind::removed, answer), Opcode::SMSG_CALENDAR_EVENT_REMOVED_ALERT).answers != 0) == answer);
    }
    auto const complained = render(event(Kind::complained, true), me, std::chrono::system_clock::now());
    BOOST_TEST_REQUIRE(complained.size() == 1U);
    BOOST_TEST(complained[0].opcode == Opcode::SMSG_COMPLAIN_RESULT);
    BOOST_TEST(complained[0].body == (std::vector<std::uint8_t>{0, 0x0C})); // 0x0C: the calendar says it, else it would wait
}

// Two packets change what the client thinks of its own invitation, whoever they are about.
BOOST_AUTO_TEST_CASE(what_is_ones_own)
{
    VersionOf const scope{Expansion::wotlk};
    auto const mine = shown<cal::Invited>(event(Kind::invited, true, me), Opcode::SMSG_CALENDAR_EVENT_INVITE);
    BOOST_TEST(static_cast<int>(mine.signs_up) == 1);
    BOOST_TEST(mine.answered_at == 77U);
    BOOST_TEST(static_cast<int>(shown<cal::Invited>(event(Kind::invited), Opcode::SMSG_CALENDAR_EVENT_INVITE).signs_up) == 0);
    BOOST_TEST(shown<cal::Uninvited>(event(Kind::uninvited, true, me), Opcode::SMSG_CALENDAR_EVENT_INVITE_REMOVED).flags == 0x400U);
    BOOST_TEST(shown<cal::Uninvited>(event(Kind::uninvited), Opcode::SMSG_CALENDAR_EVENT_INVITE_REMOVED).flags == 0U);
    BOOST_TEST(static_cast<int>(shown<cal::PutOut>(event(Kind::put_out), Opcode::SMSG_CALENDAR_EVENT_INVITE_REMOVED_ALERT).status) == 9); // no letter says it
}

BOOST_AUTO_TEST_CASE(everything_at_once)
{
    VersionOf const scope{Expansion::wotlk};
    auto const list = shown<cal::List>(event(Kind::list, true, me), Opcode::SMSG_CALENDAR_SEND_CALENDAR);
    BOOST_TEST_REQUIRE(list.events.size() == 1U);
    BOOST_TEST_REQUIRE(list.invites.size() == 1U);
    BOOST_TEST(list.invites[0].creator == me);
    BOOST_TEST(list.unix_now > list.reset_base);
    BOOST_TEST(list.now != 0U);
    auto open = event(Kind::opened, true);
    open.news.made = msg::CalendarMade::added;
    auto const opened = shown<cal::Opened>(open, Opcode::SMSG_CALENDAR_SEND_EVENT);
    BOOST_TEST(static_cast<int>(opened.made) == 1);
    BOOST_TEST(opened.guests.at(0).invite == 9U);
    BOOST_TEST(opened.guild == 3U);
    BOOST_TEST(shown<cal::Members>(event(Kind::members, true), Opcode::SMSG_CALENDAR_FILTER_GUILD).members.at(0).guid == other);
}

BOOST_AUTO_TEST_CASE(what_waits_and_how_much_it_may_ask)
{
    CalendarSession session;
    auto const now = std::chrono::steady_clock::now();
    for (int i = 0; i < 10; ++i)
        BOOST_TEST(session.take(now));
    BOOST_TEST(!session.take(now));
    BOOST_TEST(session.take(now + 1s));
    BOOST_TEST(!session.waits());
    session.answered(); // of nothing
    session.asked();
    BOOST_TEST(session.waits());
    session.answered();
    BOOST_TEST(!session.waits());
}

BOOST_AUTO_TEST_SUITE_END()
