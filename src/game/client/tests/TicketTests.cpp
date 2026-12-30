// SPDX-License-Identifier: MIT
// The tickets to the game masters, as each version's client writes and reads them.
#include "Bytes.h"

#include "game/client/Version.h"
#include "game/client/packets/Ticket.h"

using namespace cm::client;
using namespace cm::client::testing;

BOOST_AUTO_TEST_SUITE(tickets)

// Written by hand, from what each client puts there; behind the text, what was said around it.
BOOST_AUTO_TEST_CASE(a_new_one)
{
    std::string const place = "f1000000" "00000c42" "00002040" "0000c0bf"; // map 241; 35, 2.5, -1.5
    std::string const text = "48656c7000";                                 // "Help"
    struct Case
    {
        Expansion version;
        std::string hex;
        std::size_t least; // of its bytes: what is behind is not looked at
        std::uint8_t category;
    };
    for (auto const& [version, hex, least, category] : {
             Case{Expansion::classic, "01" + place + text + "5200", 24, 1},
             Case{Expansion::classic, "02" + place + text + "5200" "01000000" "05000000" "02000000" "789c", 24, 2},
             Case{Expansion::tbc, place + text + "11000000" "00000000" "00000000", 25, 0},
             Case{Expansion::wotlk, place + text + "11000000" "01" "01000000" "05000000" "02000000" "789c", 26, 0},
         })
    {
        VersionOf const scope{version};
        auto const body = from_hex(hex);
        auto const read = read_ticket_create(body);
        BOOST_TEST_REQUIRE(read.has_value());
        BOOST_TEST(read->category == category);
        BOOST_TEST(read->map == 241U);
        BOOST_TEST(read->x == 35.0F);
        BOOST_TEST(read->y == 2.5F);
        BOOST_TEST(read->z == -1.5F);
        BOOST_TEST(read->text == "Help");
        for (std::size_t size = 0; size < body.size(); ++size)
            BOOST_TEST(read_ticket_create(std::span{body}.first(size)).has_value() == (size >= least), size);
        BOOST_TEST(read_ticket_create(write_ticket_create(*read))->text == "Help");
    }
}

BOOST_AUTO_TEST_CASE(another_text)
{
    for (auto const version : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
    {
        VersionOf const scope{version};
        auto const read = same_bytes(version == Expansion::classic ? "0348656c7000" : "48656c7000", read_ticket_update, write_ticket_update);
        BOOST_TEST(read.text == "Help");
        BOOST_TEST(read.category == (version == Expansion::classic ? 3 : 0));
    }
}

BOOST_AUTO_TEST_CASE(what_is_answered)
{
    BOOST_TEST(write_ticket_answer(TicketAnswer::created) == from_hex("02000000"), boost::test_tools::per_element());
    BOOST_TEST(write_ticket_answer(TicketAnswer::deleted) == from_hex("09000000"), boost::test_tools::per_element());
    BOOST_TEST(write_ticket_error() == from_hex("00000000"), boost::test_tools::per_element());
    BOOST_TEST(write_ticket_news(TicketNews::closed) == from_hex("02000000"), boost::test_tools::per_element());
    // Two numbers that are not 0, the text, and four parts, always.
    BOOST_TEST(write_ticket_response(258, "Hi", "Yo") == from_hex("0201000002010000" "486900" "596f00" "000000"), boost::test_tools::per_element());
    // No more than the client has room for: it would lose the answer behind a text that is too long.
    auto const long_one = write_ticket_response(1, std::string(2500, 'a'), std::string(5000, 'b'));
    BOOST_TEST(long_one.size() == 8U + 2000U + 4000U + 3U);
}

BOOST_AUTO_TEST_SUITE_END()
