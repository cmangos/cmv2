// SPDX-License-Identifier: MIT
// The packets of the calendar: those that the official servers sent as they were seen, the others as the client reads and writes them.
#include "Bytes.h"

#include "game/client/Version.h"
#include "game/client/packets/Calendar.h"

using namespace cm::client;
using namespace cm::client::testing;
namespace cal = cm::client::calendar;

namespace
{

template <class Told>
Told seen(std::string_view hex)
{
    return same_bytes(hex, cal::read<Told>, cal::write<Told>);
}

cal::Asked asked(Opcode opcode, std::string_view hex)
{
    return same_bytes(hex, [opcode](auto body) { return cal::read_asked(opcode, body); }, [opcode](auto const& it) { return cal::write_asked(opcode, it); });
}

} // namespace

BOOST_AUTO_TEST_SUITE(the_calendar)

BOOST_AUTO_TEST_CASE(as_the_official_servers_sent_them)
{
    VersionOf const scope{Expansion::wotlk};
    // An empty one, with the days when the raids begin again.
    auto const list = seen<cal::List>(
        "0000000000000000cb4caa4cf5cd900a00000000f037b2431700000070020000803a09000000000015020000803a09000000000068020000803a090000000000d5010000803a0900000000003402"
        "0000803a090000000000fd01000080f40300300b010013020000803a09000000000035020000803a09000000000067020000803a09000000000026020000803a0900000000003802000080f40300"
        "00000000f9000000803a09000000000099010000803a09000000000044020000803a09000000000020020000803a0900000000003501000080f40300300b010014020000803a0900000000001602"
        "0000803a09000000000024020000803a0900000000005b020000803a090000000000d4020000803a09000000000077020000803a09000000000089020000803a09000000000000000000");
    BOOST_TEST(list.resets.size() == 23U);
    BOOST_TEST(list.reset_base == cal::List{}.reset_base);
    BOOST_TEST(seen<cal::Removed>("00095c17000000000040b4260a").event == 0x175C09U);
    BOOST_TEST(seen<cal::Result>("00000000000019000000").error == 25U);
    BOOST_TEST(seen<cal::Pending>("00000000").count == 0U);
    // To a member of a guild: no invitation yet, "not signed up".
    auto const alert = seen<cal::Alert>("3f6917000000000052616964000025300a0004000000000000e300000000000000000000000700cf0210ee028002cf0210ee028002");
    BOOST_TEST(alert.title == "Raid");
    BOOST_TEST(static_cast<int>(alert.status) == 7);
    BOOST_TEST(alert.invite == 0U);
    BOOST_TEST(alert.dungeon == 227U);
    BOOST_TEST(alert.creator == alert.by);
}

BOOST_AUTO_TEST_CASE(what_it_is_told)
{
    VersionOf const scope{Expansion::wotlk};
    std::string const event = "0500000000000000";
    std::string const invite = "0900000000000000";
    auto const its = seen<cal::Invited>("0107" + event + invite + "50" "06" "01" "11223344" "01");
    BOOST_TEST(its.answered_at == 0x44332211U);
    BOOST_TEST(static_cast<int>(seen<cal::Invited>("0107" + event + invite + "50" "00" "00" "01").answers) == 1); // no time then
    BOOST_TEST(seen<cal::Uninvited>("0107" + event + "00040000" "01").flags == 0x400U);
    BOOST_TEST(static_cast<int>(seen<cal::StatusNow>("0107" + event + "01000000" "00040000" "02" "01" "03000000").status) == 2);
    BOOST_TEST(static_cast<int>(seen<cal::RankNow>("0107" + event + "01" "00").rank) == 1);
    BOOST_TEST(seen<cal::PutOut>(event + "01000000" "00040000" "09").event == 5U);
    BOOST_TEST(seen<cal::Members>("02000000" "0107" "50" "00" "01").members.size() == 2U);
    BOOST_TEST(seen<cal::Changed>("01" + event + "01000000" "10000000" "02000000" "03" "ffffffff" "414200" "4300" "01" "64000000" "04000000").text == "C");
    auto const opened = seen<cal::Opened>("01" "0107" + event + "414200" "4300" "00" "00" "64000000" "e3000000" "01000000" "02000000" "00000000" "00000000" "01000000" "0107" "50"
                                          "03" "02" "00" + invite + "00000000" "00");
    BOOST_TEST(opened.guests.at(0).invite == 9U);
    auto const list = seen<cal::List>("01000000" + event + invite + "00" "02" "00" "0107" "01000000" + event + "414200" "00000000" "01000000" "01000000" "e3000000" "0107" "00000000"
                                      "00000000" "00000000" "00000000" "00000000" "00000000");
    BOOST_TEST(list.events.at(0).title == "AB");
    // Longer than its room, a text would hide all that follows.
    BOOST_TEST(cal::read<cal::Alert>(cal::write(cal::Alert{.event = 1, .title = std::string(200, 'x'), .by = 3}))->title.size() == 127U);
}

BOOST_AUTO_TEST_CASE(what_it_asks)
{
    VersionOf const scope{Expansion::wotlk};
    std::string const event = "0500000000000000";
    std::string const own = "0900000000000000";
    std::string const other = "0a00000000000000";
    std::string const body = "414200" "4300" "00" "00" "64000000" "ffffffff" "02000000" "00000000";
    BOOST_TEST(asked(Opcode::CMSG_CALENDAR_ADD_EVENT, body + "01000000" "01000000" "0107" "00" "01").guests.at(0).guid == 7U);
    BOOST_TEST(asked(Opcode::CMSG_CALENDAR_ADD_EVENT, body + "40000000").guests.empty()); // an announcement: nobody
    BOOST_TEST(asked(Opcode::CMSG_CALENDAR_UPDATE_EVENT, event + own + body + "10000000").flags == 0x10U);
    BOOST_TEST(asked(Opcode::CMSG_CALENDAR_EVENT_INVITE, event + own + "426f6200" "01" "00").name == "Bob");
    BOOST_TEST(asked(Opcode::CMSG_CALENDAR_EVENT_RSVP, event + own + "08000000").value == 8U);
    BOOST_TEST(asked(Opcode::CMSG_CALENDAR_EVENT_SIGNUP, event + "01").value == 1U);
    BOOST_TEST(asked(Opcode::CMSG_CALENDAR_EVENT_REMOVE_INVITE, "0107" + other + own + event).invite == 10U);
    BOOST_TEST(asked(Opcode::CMSG_CALENDAR_EVENT_STATUS, "0107" + event + other + own + "05000000").invite == 10U);
    BOOST_TEST(asked(Opcode::CMSG_CALENDAR_EVENT_MODERATOR_STATUS, "0107" + event + other + own + "01000000").event == 5U);
    BOOST_TEST(asked(Opcode::CMSG_CALENDAR_COPY_EVENT, event + own + "02000000").time == 2U);
    BOOST_TEST(asked(Opcode::CMSG_CALENDAR_COMPLAIN, "0700000000000000" + event + own).event == 5U);
    BOOST_TEST(asked(Opcode::CMSG_CALENDAR_GUILD_FILTER, "010000005000000009000000").level_to == 80U);
    BOOST_TEST(asked(Opcode::CMSG_CALENDAR_GET_EVENT, event).event == 5U);
    // From the window of the event 17 bytes, from the menu of the calendar 20. None other.
    for (std::size_t size = 0; size < 24; ++size)
    {
        std::vector<std::uint8_t> bytes(size);
        if (!bytes.empty())
            bytes[0] = 5;
        auto const read = cal::read_asked(Opcode::CMSG_CALENDAR_REMOVE_EVENT, bytes);
        BOOST_TEST(read.has_value() == (size == 17 || size == 20), size);
        if (read)
            BOOST_TEST(read->event == 5U);
    }
    BOOST_TEST(!cal::read_asked(Opcode::CMSG_PING, {}).has_value());
    // More guests than there are bytes: no memory is taken for them.
    BOOST_TEST(!cal::read_asked(Opcode::CMSG_CALENDAR_ADD_EVENT, from_hex(body + "01000000" "ffffffff")).has_value());
}

BOOST_AUTO_TEST_SUITE_END()
