// SPDX-License-Identifier: MIT
// Letters between two clients of each version, with the real services: a login, a store, a relay, a map. What falls on the way: each item and each coin
// is still in one place.
#define BOOST_TEST_MODULE map_mail_play
#include <boost/test/included/unit_test.hpp>

#include "PlayBench.h"

#include "game/client/packets/Gossip.h"
#include "game/client/packets/Mail.h"
#include "map/world/Items.h"

#include <cm/store/Database.h>

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;
using client::MailAction;
using client::MailError;
using client::MailResult;
using client::MailWritten;

namespace
{

constexpr std::int64_t jerky = 117;
constexpr std::int64_t shirt = 38;

std::int64_t number(PlayBench const& bench, std::string const& sql)
{
    auto db = store::Database::open(bench.store_file(), {}).value();
    return db.scalar_int64(sql).value().value_or(0);
}
std::int64_t has(PlayBench const& bench, std::uint64_t guid, std::int64_t entry)
{
    return number(bench, std::format("SELECT sum(stack_count) FROM item WHERE holder_kind = 1 AND holder_id = {} AND entry = {}", guid, entry));
}
std::int64_t in_letters(PlayBench const& bench, std::int64_t entry)
{
    return number(bench, std::format("SELECT sum(stack_count) FROM item WHERE holder_kind = 2 AND entry = {}", entry));
}
std::int64_t money_of(PlayBench const& bench, std::uint64_t guid)
{
    return number(bench, std::format("SELECT money FROM character_progress WHERE character_id = {}", guid));
}

constexpr std::uint64_t first_mailbox = 0xF110ULL << 48U | std::uint64_t{142075} << 24U | 1U; // of its map

struct Writer
{
    Player& player;
    std::uint64_t guid = 0;
    std::uint64_t mailbox = first_mailbox;
    std::vector<std::uint64_t> items{}; // those it came with: a shirt, a sword, jerky

    std::optional<MailResult> result(std::chrono::milliseconds timeout = 10s) const
    {
        auto const body = player.wait_for(Opcode::SMSG_SEND_MAIL_RESULT, timeout);
        VersionOf const scope{player.version()};
        return body ? std::optional{client::read_mail_result(*body).value()} : std::nullopt;
    }
    void write(MailWritten mail) const
    {
        VersionOf const scope{player.version()};
        mail.mailbox = mailbox;
        if (mail.subject.empty())
            mail.subject = "Hello";
        player.send(Opcode::CMSG_SEND_MAIL, client::write_send_mail(mail));
    }
    MailError sends(MailWritten const& mail) const
    {
        write(mail);
        auto const said = result();
        BOOST_REQUIRE(said.has_value());
        return said->error;
    }
    client::MailList box() const
    {
        VersionOf const scope{player.version()};
        player.send(Opcode::CMSG_GET_MAIL_LIST, client::write_npc_guid(mailbox));
        auto const body = player.wait_for(Opcode::SMSG_MAIL_LIST_RESULT, 10s);
        BOOST_REQUIRE(body.has_value());
        return client::read_mail_list(*body).value();
    }
    MailError asks(Opcode opcode, std::uint32_t mail, std::uint32_t item = 0) const
    {
        VersionOf const scope{player.version()};
        client::MailAsked const one{.mailbox = mailbox, .mail = mail, .item = item};
        player.send(opcode, opcode == Opcode::CMSG_MAIL_TAKE_ITEM ? client::write_mail_take_item(one) : client::write_mail_asked(one));
        auto const said = result();
        BOOST_REQUIRE(said.has_value());
        return said->error;
    }
    float next() const
    {
        VersionOf const scope{player.version()};
        player.send(Opcode::MSG_QUERY_NEXT_MAIL_TIME);
        return client::read_next_mail_time(player.wait_for(Opcode::MSG_QUERY_NEXT_MAIL_TIME, 10s).value()).value().seconds;
    }
    void enter(PlayBench& bench)
    {
        bench.enter(player);
        items.clear();
        std::ranges::copy_if(player.came_along, std::back_inserter(items), [](std::uint64_t one) { return one >> 48U == world::items_guid >> 48U; });
    }
};

// Both have what they begin with, and came again: what they carry is known. Maria puts a mailbox down.
std::pair<Writer, Writer> two(PlayBench& bench, Expansion version)
{
    Writer maria{bench.master_in_world(version, "Maria")};
    Writer bob{bench.in_world(version, "Bob")};
    for (auto* const one : {&maria, &bob})
    {
        one->guid = bench.guid(version, one == &maria ? "Maria" : "Bob");
        BOOST_REQUIRE(eventually([&] { return has(bench, one->guid, jerky) == 4; }));
        PlayBench::log_out(one->player);
    }
    maria.enter(bench);
    BOOST_REQUIRE(maria.items.size() == 3U);
    PlayBench::type(maria.player, ".addmoney 10000");
    PlayBench::type(maria.player, ".mailbox");
    BOOST_REQUIRE(maria.player.heard());
    return {maria, bob};
}

void without_delay(PlayBench& bench)
{
    bench.ok("rule.set", {{"name", "mail.delay"}, {"value", "0"}});
    BOOST_REQUIRE(eventually([&] { // that, and the time to log out
        auto const log = bench.log();
        std::size_t told = 0;
        for (auto at = log.find("2 changes of the original rules"); at != std::string::npos; at = log.find("2 changes of the original rules", at + 1))
            ++told;
        return told == versions.size();
    }));
}

} // namespace

BOOST_AUTO_TEST_CASE(letters_of_two_players)
{
    PlayBench bench{{.saves = 50ms, .items = true}};
    without_delay(bench);
    for (auto const version : versions)
        BOOST_TEST_CONTEXT(static_cast<int>(version))
        {
            auto [maria, bob] = two(bench, version);
            BOOST_TEST((maria.sends({.to = "Nobody"}) == MailError::nobody));
            BOOST_TEST((maria.sends({.to = "maria"}) == MailError::to_oneself));
            // He is not there.
            BOOST_TEST((maria.sends({.to = "bob", .subject = "Some jerky", .body = "Eat.", .items = {maria.items.at(2)}, .money = 500}) == MailError::none));
            BOOST_TEST(has(bench, maria.guid, jerky) == 0);
            BOOST_TEST(in_letters(bench, jerky) == 4);
            BOOST_TEST(money_of(bench, maria.guid) == 9470);

            bob.enter(bench);
            BOOST_TEST(bob.next() == 0.0F);
            auto list = bob.box();
            BOOST_REQUIRE(list.mails.size() == 1U);
            auto const letter = list.mails.front();
            BOOST_TEST(letter.subject == "Some jerky");
            BOOST_TEST(letter.sender == maria.guid);
            BOOST_TEST(letter.money == 500U);
            BOOST_TEST(letter.days > 29.9F);
            BOOST_REQUIRE(letter.items.size() == 1U);
            if (version == Expansion::wotlk)
                BOOST_TEST(letter.body == "Eat.");
            else
            {
                VersionOf const scope{version};
                bob.player.send(Opcode::CMSG_ITEM_TEXT_QUERY, client::write_item_text_query({.text = letter.text}));
                auto const text = bob.player.wait_for(Opcode::SMSG_ITEM_TEXT_QUERY_RESPONSE, 10s);
                BOOST_REQUIRE(text.has_value());
                BOOST_TEST((std::string{text->begin() + 4, text->end() - 1} == "Eat."));
            }
            BOOST_TEST((bob.asks(Opcode::CMSG_MAIL_TAKE_ITEM, letter.mail, letter.items.front().item) == MailError::none));
            BOOST_TEST(has(bench, bob.guid, jerky) == 8); // on his own
            BOOST_TEST((bob.asks(Opcode::CMSG_MAIL_TAKE_MONEY, letter.mail) == MailError::none));
            BOOST_TEST((bob.asks(Opcode::CMSG_MAIL_TAKE_MONEY, letter.mail) != MailError::none));
            BOOST_TEST(money_of(bench, bob.guid) == 500);
            BOOST_TEST((bob.asks(Opcode::CMSG_MAIL_DELETE, letter.mail) == MailError::none));
            BOOST_TEST(number(bench, "SELECT count(*) FROM mail") == 0);

            // He is there: he hears of it. Her shirt, for 300; he sends it back, then pays.
            BOOST_TEST((maria.sends({.to = "Bob", .items = {maria.items.at(0)}, .price = 300}) == MailError::none));
            BOOST_REQUIRE(bob.player.wait_for(Opcode::SMSG_RECEIVED_MAIL, 10s).has_value());
            list = bob.box();
            BOOST_REQUIRE(list.mails.size() == 1U);
            BOOST_TEST(list.mails.front().days < 3.01F);
            BOOST_TEST((bob.asks(Opcode::CMSG_MAIL_RETURN_TO_SENDER, list.mails.front().mail) == MailError::none));
            BOOST_REQUIRE(maria.player.wait_for(Opcode::SMSG_RECEIVED_MAIL, 10s).has_value());
            list = maria.box();
            BOOST_REQUIRE(list.mails.size() == 1U);
            BOOST_TEST(list.mails.front().price == 0U);
            BOOST_TEST((list.mails.front().flags & client::mail_flag::returned) != 0U);
            BOOST_TEST((maria.asks(Opcode::CMSG_MAIL_TAKE_ITEM, list.mails.front().mail, list.mails.front().items.front().item) == MailError::none));
            BOOST_TEST(has(bench, maria.guid, shirt) == 1);
            PlayBench::log_out(maria.player);
            maria.enter(bench);
            PlayBench::type(maria.player, ".mailbox"); // the other one went with her
            BOOST_REQUIRE(maria.player.heard());
            maria.mailbox += 1;
            bob.mailbox += 1;
            BOOST_TEST((maria.sends({.to = "Bob", .items = {maria.items.at(0)}, .price = 300}) == MailError::none));
            list = bob.box();
            BOOST_REQUIRE(list.mails.size() == 1U);
            BOOST_TEST((bob.asks(Opcode::CMSG_MAIL_TAKE_ITEM, list.mails.front().mail, list.mails.front().items.front().item) == MailError::none));
            BOOST_TEST(money_of(bench, bob.guid) == 200);
            BOOST_TEST(has(bench, bob.guid, shirt) == 2);
            list = maria.box();
            auto const paid = std::ranges::find(list.mails, 300U, &client::MailShown::money);
            BOOST_REQUIRE((paid != list.mails.end()));
            BOOST_TEST((paid->flags & client::mail_flag::payment) != 0U);
            BOOST_TEST((maria.asks(Opcode::CMSG_MAIL_TAKE_MONEY, paid->mail) == MailError::none));
            PlayBench::log_out(maria.player);
            PlayBench::log_out(bob.player);
            BOOST_TEST(number(bench, std::format("SELECT sum(money) FROM character_progress WHERE character_id IN ({}, {})", maria.guid, bob.guid)) == 10'000 - 3 * 30);
            BOOST_REQUIRE(number(bench, "SELECT count(*) FROM item WHERE holder_kind = 2") == 0);
            auto db = store::Database::open(bench.store_file(), {}).value();
            BOOST_REQUIRE(db.execute_script("DELETE FROM mail").has_value()); // the next version begins with none
        }
}

// The answer of the store is late, its link falls, its player goes: the letter is sent once, and he has nothing of it any more.
BOOST_AUTO_TEST_CASE(the_answer_comes_late_or_twice)
{
    PlayBench bench{{.saves = 50ms, .items = true}};
    auto const version = Expansion::tbc;
    auto [maria, bob] = two(bench, version);
    MailWritten const mail{.to = "Bob", .items = {maria.items.at(2)}, .money = 100};
    bench.hold_the_store(true);
    std::this_thread::sleep_for(30ms);
    maria.write(mail);
    maria.write(mail); // two clicks
    BOOST_REQUIRE(eventually([&] { return in_letters(bench, jerky) == 4; }));
    BOOST_TEST(!maria.result(50ms).has_value());
    bench.cut_the_store();
    bench.hold_the_store(false);
    auto const first = maria.result();
    BOOST_REQUIRE(first.has_value());
    BOOST_TEST((first->error == MailError::none));
    // What she had before is never written again, not even for a moment: it would stay, were all to fall then.
    for (auto const until = std::chrono::steady_clock::now() + 80ms; std::chrono::steady_clock::now() < until;)
        BOOST_REQUIRE(money_of(bench, maria.guid) == 10'000 - 130);
    auto const second = maria.result();
    BOOST_REQUIRE(second.has_value());
    BOOST_TEST((second->error == MailError::bad_item)); // it is not there any more
    BOOST_TEST(number(bench, "SELECT count(*) FROM mail") == 1);

    // She leaves before she is answered.
    bench.hold_the_store(true);
    std::this_thread::sleep_for(30ms);
    maria.write({.to = "Bob", .items = {maria.items.at(0)}, .money = 50});
    maria.player.send(Opcode::CMSG_LOGOUT_REQUEST);
    BOOST_REQUIRE(eventually([&] { return in_letters(bench, shirt) == 1; }));
    std::this_thread::sleep_for(400ms); // her time is over
    bench.hold_the_store(false);
    BOOST_REQUIRE(maria.player.comes_out());
    BOOST_TEST(has(bench, maria.guid, shirt) == 0);
    BOOST_TEST(has(bench, maria.guid, jerky) == 0);
    BOOST_TEST(money_of(bench, maria.guid) == 10'000 - 100 - 50 - 60);
    maria.enter(bench);
    BOOST_TEST(maria.items.size() == 1U);

    // It comes in an hour.
    bob.enter(bench);
    BOOST_TEST(bob.next() > 3500.0F);
    PlayBench::type(maria.player, ".mailbox");
    BOOST_REQUIRE(maria.player.heard());
    BOOST_TEST(in_letters(bench, jerky) + in_letters(bench, shirt) == 5);
}

// The map, or the store, falls at any moment after the letter was sent or opened.
BOOST_AUTO_TEST_CASE(each_thing_is_in_one_place_whatever_falls)
{
    PlayBench bench{{.saves = 20ms, .items = true}};
    without_delay(bench);
    auto const version = Expansion::wotlk;
    auto [maria, bob] = two(bench, version);
    bob.enter(bench);
    auto const sum = [&](std::int64_t entry) { return number(bench, std::format("SELECT sum(stack_count) FROM item WHERE entry = {}", entry)); };
    BOOST_REQUIRE(eventually([&] { return money_of(bench, maria.guid) == 10'000; }));
    int sent = 0;
    for (int i = 0; i < 4; ++i)
        BOOST_TEST_CONTEXT("fall " << i)
        {
            auto const before = number(bench, "SELECT count(*) FROM mail");
            maria.write({.to = "Bob", .items = {maria.items.back()}, .money = 10});
            std::this_thread::sleep_for(std::chrono::milliseconds{2 * i});
            if (i % 2 == 1)
            {
                bench.stop_store();
                bench.start_store();
            }
            else
            {
                bench.kill_map();
                bench.start_map();
            }
            BOOST_REQUIRE((maria.player.comes_out() && bob.player.comes_out()));
            bench.wait_for_worlds();
            maria.enter(bench);
            bob.enter(bench);
            // Once she is there again, what was asked before is done or never will be.
            auto const now = number(bench, "SELECT count(*) FROM mail");
            sent += static_cast<int>(now - before);
            BOOST_TEST(sum(jerky) == 8);
            BOOST_TEST(has(bench, maria.guid, jerky) == (now > before ? 0 : 4));
            BOOST_TEST(maria.items.size() == (now > before ? 2U : 3U));
            BOOST_TEST(money_of(bench, maria.guid) == 10'000 - sent * 40);
            PlayBench::type(maria.player, ".mailbox");
            BOOST_REQUIRE(maria.player.heard());
            maria.mailbox = bob.mailbox = first_mailbox; // nobody was there any more
            if (now == before)
                continue;
            // He sends it back, she takes it: as it was.
            auto const list = bob.box();
            BOOST_REQUIRE(!list.mails.empty());
            auto const mail = list.mails.front().mail;
            BOOST_TEST((bob.asks(Opcode::CMSG_MAIL_RETURN_TO_SENDER, mail) == MailError::none));
            auto const hers = maria.box();
            BOOST_REQUIRE(!hers.mails.empty());
            BOOST_TEST((maria.asks(Opcode::CMSG_MAIL_TAKE_ITEM, mail, hers.mails.front().items.front().item) == MailError::none));
            PlayBench::log_out(maria.player);
            maria.enter(bench);
            PlayBench::type(maria.player, ".mailbox");
            BOOST_REQUIRE(maria.player.heard());
            maria.mailbox += 1;
            bob.mailbox += 1;
            BOOST_TEST(has(bench, maria.guid, jerky) == 4);
        }
    BOOST_TEST_MESSAGE(sent << " of 4 letters were sent before the fall");
}
