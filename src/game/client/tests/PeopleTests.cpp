// SPDX-License-Identifier: MIT
// /who, the friends and the ignored, the message of the day, in every version, as the official servers wrote them (the players'
// names replaced).
#include "game/client/packets/People.h"
#include "game/client/testing/ScopedVersion.h"
#include "game/client/tests/Bytes.h"

#include <boost/test/unit_test.hpp>

#include <string>
#include <vector>

using namespace cm::client;
using testing::ScopedVersion;
using testing::from_hex;

BOOST_AUTO_TEST_SUITE(people)

BOOST_AUTO_TEST_CASE(the_people_as_the_official_servers_and_clients_wrote_them)
{
    auto const per_element = boost::test_tools::per_element();
    ScopedVersion scope{Expansion::tbc};
    // 2.4.1: a /who of a name and its answer, with a guild then without.
    auto const asked = from_hex("00000000640000004162636465666768696a6b0000ffffffffffffffff0000000000000000");
    auto const who = read_who_request(asked);
    BOOST_TEST_REQUIRE(who.has_value());
    BOOST_TEST(who->level_max == 100u);
    BOOST_TEST(who->name == "Abcdefghijk");
    BOOST_TEST(who->races == 0xFFFFFFFFu);
    BOOST_TEST(who->zones.empty());
    BOOST_TEST(who->words.empty());
    BOOST_TEST(write_who_request(*who) == asked, per_element);
    BOOST_TEST(write_who({{{"Abcdefg", "Hijklmno", 70, 3, 4, 1, 3518}}, 1}) ==
                   from_hex("0100000001000000416263646566670048696a6b6c6d6e6f0046000000030000000400000001be0d0000"),
               per_element);
    BOOST_TEST(write_who({{{"Abcdefghij", "", 7, 9, 7, 0, 1519}}, 1}) ==
                   from_hex("01000000010000004162636465666768696a000007000000090000000700000000ef050000"),
               per_element);

    // The friends asked alone, and a list (its head: every list, 14 entries; here two of them).
    BOOST_TEST(read_contact_list_request(from_hex("01000000")).value() == contact_lists::friends);
    ContactList const list{contact_lists::all, {{0x2dc8c3, 1, "", 0, 0, 0, 0}, {0x312503, 2, "", 0, 0, 0, 0}}};
    auto const all = from_hex("0700000002000000c3c82d000000000001000000000003253100000000000200000000");
    BOOST_TEST(write_contact_list(list) == all, per_element);
    BOOST_TEST(read_contact_list(all)->lines[1].lists == contact_lists::ignored);
    BOOST_TEST(write_contact_list({contact_lists::friends, list.lines}) ==
                   from_hex("0100000001000000c3c82d0000000000010000000000"),
               per_element);

    // A friend added (offline), removed.
    auto const added = from_hex("4162636465666768696a6b0000");
    auto const add = read_add_friend(added);
    BOOST_TEST_REQUIRE(add.has_value());
    BOOST_TEST(add->name == "Abcdefghijk");
    BOOST_TEST(write_friend_status({FriendResult::added_offline, 0x778f80, "", 0, 0, 0, 0}) ==
                   from_hex("07808f77000000000000"),
               per_element);
    BOOST_TEST(read_contact_change(from_hex("808f770000000000"), false)->guid == 0x778f80u);
    BOOST_TEST(write_friend_status({FriendResult::removed, 0x778f80, "", 0, 0, 0, 0}) == from_hex("05808f770000000000"),
               per_element);
    // 2.3.0: a friend online (level 70, a rogue, its zone not told), then offline.
    BOOST_TEST(write_friend_status({FriendResult::online, 0x2dc8c3, "", 1, 0, 70, 4}) ==
                   from_hex("02c3c82d000000000001000000004600000004000000"),
               per_element);
    BOOST_TEST(write_friend_status({FriendResult::offline, 0x2dc8c3, "", 0, 0, 0, 0}) == from_hex("03c3c82d0000000000"),
               per_element);

    // The message of the day of April 2008, its four lines.
    auto const motd = from_hex(
        "0400000057656c636f6d6520746f20576f726c64206f662057617263726166742100506174636820322e34206973206e6f77206c6976"
        "652100496620796f752061726520657870657269656e63696e672067616d65706c617920697373756573206166746572207061746368"
        "696e672c20706c65617365206d616b65207375726520746f2000756e696e7374616c6c20796f7572206f75746461746564205549206d"
        "6f64732e20205468616e6b20796f752100");
    auto const lines =
        motd_lines("Welcome to World of Warcraft!\nPatch 2.4 is now live!\nIf you are experiencing gameplay issues after "
                   "patching, please make sure to \nuninstall your outdated UI mods.  Thank you!");
    BOOST_TEST(write_motd(lines) == motd, per_element);
    BOOST_TEST(read_motd(motd).value() == lines, per_element);

    // 1.12.1's lists, as the 2.3.0 servers still wrote them: two ignored.
    ScopedVersion classic{Expansion::classic};
    std::vector<ContactLine> const ignored{{0x2e35d1, 2, "", 0, 0, 0, 0}, {1, 1, "", 1, 12, 5, 4},
                                           {0x14b4a54, 2, "", 0, 0, 0, 0}};
    BOOST_TEST(write_ignore_list(ignored) == from_hex("02d1352e0000000000544a4b0100000000"), per_element);
    BOOST_TEST(write_friend_list(ignored) == from_hex("010100000000000000010c0000000500000004000000"), per_element);
}

BOOST_AUTO_TEST_CASE(the_people_are_read_bounded_in_every_version)
{
    for (auto const version : testing::all_versions)
    {
        ScopedVersion scope{version};
        BOOST_TEST_CONTEXT(cm::link::to_string(version))
        {
            bool const tbc = version != Expansion::classic;
            WhoRequest request{10, 20, "a", "b", 2, 4, {12, 40}, {"x", "y"}};
            auto const body = write_who_request(request);
            auto const back = read_who_request(body);
            BOOST_TEST_REQUIRE(back.has_value());
            BOOST_TEST(back->zones == request.zones, boost::test_tools::per_element());
            BOOST_TEST(back->words.at(1) == "y");
            for (std::size_t n = 0; n < body.size(); ++n)
                BOOST_TEST(!read_who_request(std::span{body}.first(n)).has_value());
            request.words.assign(5, "x");
            BOOST_TEST(!read_who_request(write_who_request(request)).has_value());
            request.words.clear();
            request.zones.assign(11, 1);
            BOOST_TEST(!read_who_request(write_who_request(request)).has_value());

            WhoList many;
            many.lines.assign(60, WhoLine{"Ana", "", 1, 1, 1, 1, 12});
            many.matched = 60;
            auto const shown = read_who(write_who(many));
            BOOST_TEST_REQUIRE(shown.has_value());
            BOOST_TEST(shown->lines.size() == max_who_lines);
            BOOST_TEST(shown->matched == 60u);
            BOOST_TEST(shown->lines[0].gender == (tbc ? 1 : 0));

            FriendStatus const added{FriendResult::added_online, 7, "note", 1, 12, 5, 4};
            auto const status = read_friend_status(write_friend_status(added));
            BOOST_TEST_REQUIRE(status.has_value());
            BOOST_TEST(status->note == (tbc ? "note" : ""));
            BOOST_TEST(status->class_id == 4u);
            auto const add_body = write_add_friend({"Bob", "hi"});
            auto const add = read_add_friend(add_body);
            BOOST_TEST_REQUIRE(add.has_value());
            BOOST_TEST(add->note == (tbc ? "hi" : ""));
            BOOST_TEST(!read_contact_change(std::vector<std::uint8_t>{1, 2, 3}, false).has_value());
            BOOST_TEST(read_server_text(write_server_text(std::string(2000, 'x')))->size() == max_server_message);
        }
    }
}

BOOST_AUTO_TEST_CASE(a_message_of_the_day_is_cut_in_lines_the_client_reads)
{
    BOOST_TEST(motd_lines("").empty());
    BOOST_TEST(motd_lines("\n \n").empty()); // nothing to show
    BOOST_TEST((motd_lines("a\n\nb\n") == std::vector<std::string>{"a", "", "b"}));
    // Past 99 bytes: at a space, else between two characters.
    std::string const words = std::string(60, 'a') + ' ' + std::string(60, 'b');
    BOOST_TEST((motd_lines(words) == std::vector<std::string>{std::string(60, 'a'), std::string(60, 'b')}));
    std::string accents;
    for (int i = 0; i < 60; ++i)
        accents += "\xC3\xA9";
    auto const cut = motd_lines(accents);
    BOOST_TEST_REQUIRE(cut.size() == 2u);
    BOOST_TEST(cut[0].size() == 98u);
    BOOST_TEST(cut[0] + cut[1] == accents);
    BOOST_TEST((motd_lines("mail@example.org") == std::vector<std::string>{"mail@example.org"}));
    // In its colour, and a link in one piece, whatever spaces it has.
    std::string const red = "|cffff0000";
    BOOST_TEST((motd_lines(red + std::string(85, 'a') + ' ' + std::string(20, 'b') + "|r c") ==
                std::vector<std::string>{red + std::string(85, 'a'), red + std::string(20, 'b') + "|r c"}));
    std::string const link = "|cff1eff00|Hitem:25:0:0:0|h[Worn Short Sword]|h|r";
    BOOST_TEST((motd_lines(std::string(70, 'a') + ' ' + link) == std::vector<std::string>{std::string(70, 'a'), link}));
    // Nothing is lost, and it ends, whatever is written.
    for (auto const& odd : {std::string(300, '\x80'), std::string(300, '|'), "|H" + std::string(300, 'x') + "|hy|h", red + "|cff"})
    {
        std::string all;
        for (auto const& line : motd_lines(odd))
        {
            BOOST_TEST((!line.empty() && line.size() <= max_motd_line));
            all += line;
        }
        BOOST_TEST(all == odd);
    }
}

BOOST_AUTO_TEST_SUITE_END()
