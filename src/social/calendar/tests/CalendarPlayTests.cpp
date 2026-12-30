// SPDX-License-Identifier: MIT
// The calendar with every service there is, and clients of 3.3.5a that wait for each answer as the real one does.
#define BOOST_TEST_MODULE social_calendar_play
#include <boost/test/included/unit_test.hpp>

#include "social/tests/SocialBench.h"

#include "game/client/packets/Calendar.h"
#include "game/client/packets/World.h"

using namespace cm;
using namespace cm::map::test;
namespace cal = cm::client::calendar;

BOOST_TEST_DONT_PRINT_LOG_VALUE(cm::client::Opcode)

namespace
{

constexpr auto wotlk = Expansion::wotlk;

std::uint32_t in_days(int days)
{
    return client::packed_time(std::chrono::system_clock::now() + std::chrono::days{days});
}

template <class Told>
Told next(Player& player, Opcode opcode)
{
    auto const body = player.wait_for(opcode);
    BOOST_REQUIRE_MESSAGE(body.has_value(), "never told: " << client::to_string(opcode));
    auto const read = cal::read<Told>(*body);
    BOOST_REQUIRE_MESSAGE(read.has_value(), (read ? std::string{} : read.error()));
    return *read;
}

void ask(Player& player, Opcode opcode, cal::Asked const& asked = {})
{
    player.send(opcode, cal::write_asked(opcode, asked));
}

cal::List look(Player& player)
{
    ask(player, Opcode::CMSG_CALENDAR_GET_CALENDAR);
    return next<cal::List>(player, Opcode::SMSG_CALENDAR_SEND_CALENDAR);
}

std::uint32_t pending(Player& player)
{
    ask(player, Opcode::CMSG_CALENDAR_GET_NUM_PENDING);
    return next<cal::Pending>(player, Opcode::SMSG_CALENDAR_SEND_NUM_PENDING).count;
}

} // namespace

BOOST_AUTO_TEST_SUITE(the_calendar)

BOOST_AUTO_TEST_CASE(an_evening_with_friends)
{
    SocialBench bench;
    auto& anna = bench.in_world(wotlk, "Anna");
    auto& bella = bench.in_world(wotlk, "Bella");
    auto& cora = bench.in_world(wotlk, "Cora");
    BOOST_REQUIRE(eventually([&] { return bench.people() == 3; }));
    BOOST_TEST(look(anna).events.empty());
    BOOST_TEST(pending(anna) == 0U);

    // As the window does it: each guest is asked for before the event is there.
    ask(anna, Opcode::CMSG_CALENDAR_EVENT_INVITE, {.name = "bella", .not_there = 1});
    auto const before = next<cal::Invited>(anna, Opcode::SMSG_CALENDAR_EVENT_INVITE);
    BOOST_TEST(before.guid == bench.guid(wotlk, "Bella"));
    BOOST_TEST(before.event == 0U);
    BOOST_TEST(static_cast<int>(before.answers) == 1);
    ask(anna, Opcode::CMSG_CALENDAR_ADD_EVENT, {.title = "Karazhan", .text = "At the gate", .type = 0, .time = in_days(2), .flags = 1,
                                                   .guests = {{.guid = bench.guid(wotlk, "Anna"), .status = 3, .rank = 2}, {.guid = before.guid}}});
    auto const own = next<cal::Alert>(anna, Opcode::SMSG_CALENDAR_EVENT_INVITE_ALERT);
    BOOST_TEST(static_cast<int>(own.rank) == 2);
    auto const made = next<cal::Opened>(anna, Opcode::SMSG_CALENDAR_SEND_EVENT);
    BOOST_TEST(static_cast<int>(made.made) == 1);
    BOOST_TEST(made.title == "Karazhan");
    BOOST_TEST(made.guests.size() == 2U);
    auto const alert = next<cal::Alert>(bella, Opcode::SMSG_CALENDAR_EVENT_INVITE_ALERT);
    BOOST_TEST(alert.event == made.event);
    BOOST_TEST(alert.creator == bench.guid(wotlk, "Anna"));
    BOOST_TEST(pending(bella) == 1U);

    ask(bella, Opcode::CMSG_CALENDAR_EVENT_RSVP, {.event = alert.event, .own_invite = alert.invite, .value = 1});
    BOOST_TEST(static_cast<int>(next<cal::StatusNow>(bella, Opcode::SMSG_CALENDAR_EVENT_STATUS).answers) == 1);
    auto const status = next<cal::StatusNow>(anna, Opcode::SMSG_CALENDAR_EVENT_STATUS);
    BOOST_TEST(static_cast<int>(status.status) == 1);
    BOOST_TEST(static_cast<int>(status.answers) == 0); // she had asked for nothing
    BOOST_TEST(pending(bella) == 0U);

    ask(anna, Opcode::CMSG_CALENDAR_EVENT_INVITE, {.event = made.event, .name = "Cora"});
    BOOST_TEST(next<cal::Invited>(anna, Opcode::SMSG_CALENDAR_EVENT_INVITE).guid == bench.guid(wotlk, "Cora"));
    BOOST_TEST(next<cal::Alert>(cora, Opcode::SMSG_CALENDAR_EVENT_INVITE_ALERT).title == "Karazhan");
    auto const list = look(cora);
    BOOST_REQUIRE(list.events.size() == 1U);
    BOOST_REQUIRE(list.invites.size() == 1U);
    ask(anna, Opcode::CMSG_CALENDAR_EVENT_INVITE, {.event = made.event, .name = "Cora"});
    auto const twice = next<cal::Result>(anna, Opcode::SMSG_CALENDAR_COMMAND_RESULT);
    BOOST_TEST(twice.error == 10U);
    BOOST_TEST(twice.name == "Cora");

    // Cora is away when it moves: she sees it as she comes back.
    PlayBench::log_out(cora);
    ask(anna, Opcode::CMSG_CALENDAR_UPDATE_EVENT, {.event = made.event, .title = "Gruul", .time = in_days(3), .flags = 1});
    BOOST_TEST(next<cal::Changed>(anna, Opcode::SMSG_CALENDAR_EVENT_UPDATED_ALERT).old_time == made.time);
    BOOST_TEST(next<cal::Changed>(bella, Opcode::SMSG_CALENDAR_EVENT_UPDATED_ALERT).title == "Gruul");
    bench.enter(cora);
    BOOST_TEST(look(cora).events.at(0).title == "Gruul");

    // 17 bytes, as from the window of the event.
    auto remove = cal::write_asked(Opcode::CMSG_CALENDAR_REMOVE_EVENT, {.event = made.event});
    remove.resize(17);
    anna.send(Opcode::CMSG_CALENDAR_REMOVE_EVENT, remove);
    BOOST_TEST(static_cast<int>(next<cal::Removed>(anna, Opcode::SMSG_CALENDAR_EVENT_REMOVED_ALERT).answers) == 1);
    BOOST_TEST(next<cal::Removed>(bella, Opcode::SMSG_CALENDAR_EVENT_REMOVED_ALERT).event == made.event);
    BOOST_TEST(look(bella).events.empty());
}

BOOST_AUTO_TEST_CASE(a_guild)
{
    SocialBench bench;
    auto& anna = bench.in_world(wotlk, "Anna");
    auto& bella = bench.in_world(wotlk, "Bella");
    BOOST_REQUIRE(eventually([&] { return bench.people() == 2; }));
    bench.make_guild(wotlk, "Les Gardiens", "Anna");
    SocialBench::join_guild(anna, bella, "Bella");
    // Without this right her client shows no button for it.
    BOOST_TEST((SocialBench::roster(anna).rights.at(0) & client::rank_right::events) != 0U);
    ask(anna, Opcode::CMSG_CALENDAR_GUILD_FILTER, {.level_from = 1, .level_to = 80, .lowest_rank = 9});
    BOOST_TEST(next<cal::Members>(anna, Opcode::SMSG_CALENDAR_FILTER_GUILD).members.size() == 1U);
    ask(anna, Opcode::CMSG_CALENDAR_ADD_EVENT, {.title = "Raid", .time = in_days(1), .flags = 0x400});
    auto const made = next<cal::Opened>(anna, Opcode::SMSG_CALENDAR_SEND_EVENT);
    auto const alert = next<cal::Alert>(bella, Opcode::SMSG_CALENDAR_EVENT_INVITE_ALERT);
    BOOST_TEST(static_cast<int>(alert.status) == 7);
    BOOST_TEST(alert.invite == 0U);
    ask(bella, Opcode::CMSG_CALENDAR_EVENT_SIGNUP, {.event = made.event});
    auto const mine = next<cal::Invited>(bella, Opcode::SMSG_CALENDAR_EVENT_INVITE);
    BOOST_TEST(static_cast<int>(mine.signs_up) == 1);
    BOOST_TEST(static_cast<int>(mine.status) == 6);
    BOOST_TEST(static_cast<int>(next<cal::Invited>(anna, Opcode::SMSG_CALENDAR_EVENT_INVITE).signs_up) == 0); // it is not hers
    ask(bella, Opcode::CMSG_CALENDAR_EVENT_REMOVE_INVITE, {.event = made.event, .invite = mine.invite, .own_invite = mine.invite, .guid = mine.guid});
    BOOST_TEST(static_cast<int>(next<cal::PutOut>(bella, Opcode::SMSG_CALENDAR_EVENT_INVITE_REMOVED_ALERT).status) == 9);
    BOOST_TEST(static_cast<int>(next<cal::Uninvited>(bella, Opcode::SMSG_CALENDAR_EVENT_INVITE_REMOVED).answers) == 1);
    BOOST_TEST(next<cal::Uninvited>(anna, Opcode::SMSG_CALENDAR_EVENT_INVITE_REMOVED).guid == mine.guid);
}

// Its window waits for ever otherwise.
BOOST_AUTO_TEST_CASE(whatever_falls)
{
    SocialBench bench;
    auto& anna = bench.in_world(wotlk, "Anna");
    BOOST_REQUIRE(eventually([&] { return bench.people() == 1; }));
    bench.kill_social();
    ask(anna, Opcode::CMSG_CALENDAR_ADD_EVENT, {.title = "Raid", .time = in_days(1), .flags = 1});
    BOOST_TEST(next<cal::Result>(anna, Opcode::SMSG_CALENDAR_COMMAND_RESULT).error == 8U);
    bench.start_social();
    BOOST_REQUIRE(eventually([&] { return bench.people() == 1; }));
    ask(anna, Opcode::CMSG_CALENDAR_ADD_EVENT, {.title = "Raid", .time = in_days(1), .flags = 1});
    BOOST_TEST(next<cal::Opened>(anna, Opcode::SMSG_CALENDAR_SEND_EVENT).title == "Raid");
    anna.send(Opcode::CMSG_CALENDAR_EVENT_RSVP, {1, 2, 3}); // no client writes that
    BOOST_TEST(next<cal::Result>(anna, Opcode::SMSG_CALENDAR_COMMAND_RESULT).error == 8U);
    // The store starts again: the event is there.
    bench.stop_store();
    bench.start_store();
    bench.wait_for_worlds();
    bench.wait_until_linked();
    BOOST_TEST(anna.comes_out());
    BOOST_REQUIRE(eventually([&] {
        auto const list = anna.list();
        return list && !list->empty();
    }));
    bench.enter(anna);
    BOOST_TEST(look(anna).events.size() == 1U);
}

// The same numbers are of other packets before 3.3.5a.
BOOST_AUTO_TEST_CASE(the_versions_before)
{
    SocialBench bench;
    for (auto const version : {Expansion::classic, Expansion::tbc})
    {
        auto& anna = bench.in_world(version, "Anna");
        BOOST_TEST(anna.heard());
    }
}

BOOST_AUTO_TEST_SUITE_END()
