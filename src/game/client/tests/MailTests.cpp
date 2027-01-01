// SPDX-License-Identifier: MIT
// The mail, byte by byte where a client would lose the rest.
#include "game/client/packets/Mail.h"

#include "game/client/Version.h"

#include <boost/test/unit_test.hpp>

#include <array>
#include <string>
#include <vector>

using namespace cm;
using namespace cm::client;
using link::Expansion;
using Bytes = std::vector<std::uint8_t>;

namespace
{

constexpr std::array versions{Expansion::classic, Expansion::tbc, Expansion::wotlk};

MailShown letter()
{
    MailShown out{.mail = 0x01020304, .from = MailFrom::player, .sender = 7, .subject = "Hi", .text = 9, .body = "You", .money = 5, .price = 6, .flags = 0x10, .days = 1, .template_id = 0};
    MailItem item{.slot = 0, .item = 1, .entry = 25, .random_property = -3, .suffix = 4, .count = 2, .charges = -1, .max_durability = 20, .durability = 19};
    item.enchantments[0] = {1900, 0, 0};
    out.items.push_back(item);
    return out;
}

} // namespace

BOOST_AUTO_TEST_SUITE(mail)

BOOST_AUTO_TEST_CASE(the_list_of_each_version)
{
    std::vector const one{letter()};
    {
        VersionOf const scope{Expansion::classic};
        Bytes const wanted{1, 4, 3, 2, 1, 0, 7, 0, 0, 0, 0, 0, 0, 0, 'H', 'i', 0, 9, 0, 0, 0, 0, 0, 0, 0, 41, 0, 0, 0, 25, 0, 0, 0, 0x6C, 7, 0, 0, 0xFD, 0xFF, 0xFF, 0xFF, 4, 0, 0, 0, 2, 0xFF, 0xFF,
            0xFF, 0xFF, 20, 0, 0, 0, 19, 0, 0, 0, 5, 0, 0, 0, 6, 0, 0, 0, 0x10, 0, 0, 0, 0, 0, 0x80, 0x3F, 0, 0, 0, 0};
        BOOST_TEST(write_mail_list(one, 1) == wanted, boost::test_tools::per_element());
    }
    for (auto const version : {Expansion::tbc, Expansion::wotlk})
    {
        VersionOf const scope{version};
        auto const body = write_mail_list(one, 60);
        bool const last = version == Expansion::wotlk;
        std::size_t const head = last ? 5 : 1;
        // size, letter, kind, who, 7 or 8 numbers, subject, body, items, one item
        std::size_t const size = 2 + 4 + 1 + 8 + (last ? 7 : 8) * 4 + 3 + (last ? 4 : 0) + 1 + 1 + 4 + 4 + (last ? 84 : 72) + 4 + 4 + (last ? 4 : 1) + 12 + (last ? 1 : 0);
        BOOST_TEST(body.size() == head + size);
        BOOST_TEST(static_cast<std::size_t>(body.at(head) | body.at(head + 1) << 8) == size);
        BOOST_TEST(read_mail_list(body)->total == (last ? 60U : 1U));
    }
    for (auto const version : versions)
    {
        VersionOf const scope{version};
        auto wanted = letter();
        (version == Expansion::wotlk ? wanted.text = 0U : (wanted.body.clear(), 0U));
        if (version == Expansion::classic)
            wanted.items.front().item = 0;
        auto const read = read_mail_list(write_mail_list(one, 1));
        BOOST_REQUIRE(read.has_value());
        BOOST_TEST((read->mails == std::vector{wanted}));
    }
}

// Each client takes the number of who it is from for the kinds it knows alone.
BOOST_AUTO_TEST_CASE(whom_a_letter_is_from)
{
    for (auto const version : versions)
        for (auto const from : {MailFrom::player, MailFrom::auction, MailFrom::creature, MailFrom::object, MailFrom::nobody})
        {
            VersionOf const scope{version};
            auto one = letter();
            one.from = from;
            auto const size = write_mail_list(std::vector{one}, 1).size();
            one.from = MailFrom::player;
            auto const as_a_player = write_mail_list(std::vector{one}, 1).size();
            BOOST_TEST(as_a_player - size == (from == MailFrom::player ? 0U : from == MailFrom::nobody && version != Expansion::wotlk ? 8U : 4U));
        }
}

BOOST_AUTO_TEST_CASE(texts_and_packets_within_what_a_client_holds)
{
    VersionOf const scope{Expansion::wotlk};
    auto one = letter();
    one.subject = std::string(254, 'a') + "é";
    one.body = std::string(9000, 'b');
    auto const read = read_mail_list(write_mail_list(std::vector{one}, 1)).value();
    BOOST_TEST(read.mails.front().subject == std::string(254, 'a'));
    BOOST_TEST(read.mails.front().body.size() == max_mail_body_bytes);
    auto const many = write_mail_list(std::vector<MailShown>(50, one), 50);
    BOOST_TEST(many.size() < 32'767U);
    BOOST_TEST(read_mail_list(many)->mails.size() == 3U);
    BOOST_TEST(read_mail_list(many)->total == 50U);
    BOOST_TEST(read_mail_list(write_mail_list(std::vector<MailShown>(300, MailShown{}), 300))->mails.size() == 255U);
}

BOOST_AUTO_TEST_CASE(one_that_is_sent)
{
    for (auto const version : versions)
    {
        VersionOf const scope{version};
        MailWritten mail{.mailbox = 3, .to = "Bob", .subject = "s", .body = "", .items = {11}, .money = 4, .price = 0};
        if (version != Expansion::classic)
            mail.items.push_back(12);
        auto body = write_send_mail(mail);
        BOOST_TEST((read_send_mail(body).value() == mail));
        for (std::size_t size = 0; size + 9 < body.size(); ++size) // the last nine are zeros that nobody reads
            BOOST_TEST(!read_send_mail(std::span{body}.first(size)).has_value());
        mail.items.assign(13, 1);
        if (version != Expansion::classic)
            BOOST_TEST(read_send_mail(write_send_mail(mail))->too_many);
    }
}

BOOST_AUTO_TEST_CASE(a_result)
{
    MailResult const taken{.mail = 5, .action = MailAction::take_item, .item = 1, .carried = 40};
    MailResult const full{.mail = 5, .action = MailAction::take_item, .error = MailError::bag_error, .bag_error = 50};
    for (auto const version : versions)
    {
        VersionOf const scope{version};
        BOOST_TEST(write_mail_result(taken).size() == (version == Expansion::classic ? 12U : 20U));
        BOOST_TEST((write_mail_result(full) == Bytes{5, 0, 0, 0, 2, 0, 0, 0, 1, 0, 0, 0, 50, 0, 0, 0}));
        BOOST_TEST(write_mail_result({.action = MailAction::take_item, .error = MailError::internal}).size() == 12U);
    }
}

BOOST_AUTO_TEST_CASE(what_waits)
{
    MailSender const maria{.sender = 7, .seconds = -2};
    std::vector const four{maria, MailSender{.from = MailFrom::creature, .sender = 8, .seconds = 3}, maria, maria};
    for (auto const version : versions)
    {
        VersionOf const scope{version};
        auto const body = write_next_mail_time(0, four);
        BOOST_TEST(body.size() == (version == Expansion::classic ? 4U : 8U + (3 * 24U)));
        auto const read = read_next_mail_time(body).value();
        if (version != Expansion::classic)
            BOOST_TEST((read.senders == std::vector(four.begin(), four.begin() + 3)));
        BOOST_TEST(write_next_mail_time(no_mail).size() == (version == Expansion::classic ? 4U : 8U));
    }
}

BOOST_AUTO_TEST_SUITE_END()
