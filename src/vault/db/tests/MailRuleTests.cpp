// SPDX-License-Identifier: MIT
// The mail: what depends on who is written to, a stack that goes on another, a text copied once, what is thrown away with a letter, what is shown first.
#include "Bags.h"

#include "vault/db/Mail.h"

#include <algorithm>

using namespace cm;
using namespace cm::vault;
using namespace cm::vault::test;
using msg::EconomyResult;

namespace
{

constexpr std::uint32_t day = 86'400;

// Maria has a sword (slot 30) and 12 of a cloth (31), and 10 000; Bob has 7 of it (23), and 500.
struct Letters : Bags
{
    std::int64_t sword = first;
    std::int64_t cloth = first + 1;
    std::int64_t his = first + 2;
    Seq m_seq = 2;
    Seq b_seq = 2;
    std::int64_t at = now;

    Letters()
    {
        applied(of_maria(1, {item(sword, 30, 25), item(cloth, 31, 26, 12)}, 10'000));
        applied(of_bob(1, {item(his, 23, 26, 7)}, 500));
    }
    template <class T>
    Acted ask(T const& wanted)
    {
        auto const done = db->transaction([&] { return mail(*db, here, wanted, at); });
        BOOST_REQUIRE_MESSAGE(done, (done ? std::string{} : store::describe(done.error())));
        return *done;
    }
    msg::EconomyParty by_bob() { return {bob, b, b_seq++}; }
    msg::MailSend to_bob(std::vector<msg::ItemExpected> items = {}, std::uint32_t money = 0)
    {
        return {.key = 1, .sender = {maria, m, m_seq++}, .recipient = "Bob", .subject = "Hello", .body = "A letter for you.", .money = money, .postage = 30, .items = std::move(items),
            .item_limit = 12, .deliver_in = 3600, .own_deliver_in = 5, .expire_in = 30 * day};
    }
    msg::ItemExpected hers(std::int64_t id, std::uint16_t slot, std::uint32_t count = 1) const
    {
        return {from_db(id), {msg::OwnerKind::character, maria, 0, slot}, count};
    }
    std::int64_t number(std::string const& sql) { return db->scalar_int64(sql)->value_or(-1); }
    msg::MailListReply box(bool with_text = false)
    {
        auto out = mailbox(*db, here, {.character = bob, .epoch = b, .limit = 50, .with_text = with_text}, at).value();
        BOOST_TEST(link::encode(out).has_value());
        return out;
    }
};

} // namespace

BOOST_FIXTURE_TEST_SUITE(letters_by_the_rules, Letters)

BOOST_AUTO_TEST_CASE(it_depends_on_who_receives_it)
{
    auto const race = number(std::format("SELECT race FROM character_identity WHERE character_id = {}", bob));
    auto wanted = to_bob();
    wanted.races = ~(1U << (race - 1)) & 0x7FFU;
    BOOST_TEST((ask(wanted).reply.result == EconomyResult::wrong_side));
    wanted = to_bob();
    wanted.races = 1U << (race - 1);
    wanted.own_only = true;
    auto const account = number(std::format("SELECT account_id FROM character_identity WHERE character_id = {}", maria));
    BOOST_REQUIRE(db->exec("UPDATE character_identity SET account_id = ? WHERE character_id = ?", account + 1, bob).has_value());
    BOOST_TEST((ask(wanted).reply.result == EconomyResult::other_account));
    wanted = to_bob();
    BOOST_TEST(ask(wanted).told.at(0).arrives_at == at + 3600);
    BOOST_REQUIRE(db->exec("UPDATE character_identity SET account_id = ? WHERE character_id = ?", account, bob).has_value());
    wanted = to_bob();
    wanted.own_only = true;
    BOOST_TEST(ask(wanted).told.at(0).arrives_at == at + 5);
    BOOST_TEST(number("SELECT count(*) FROM mail") == 2);
}

BOOST_AUTO_TEST_CASE(a_stack_goes_on_another)
{
    auto const mail = ask(to_bob({hers(cloth, 31, 12)})).reply.record;
    at += 3600;
    msg::MailTakeItem take{.key = 1, .receiver = by_bob(), .mail = mail, .item = {from_db(cloth), {msg::OwnerKind::mail, mail, 0, 0}, 12},
        .to = {msg::OwnerKind::character, bob, 0, 23}, .onto = from_db(his), .onto_count = 6, .expire_in = day};
    BOOST_TEST((ask(take).reply.result == EconomyResult::item_not_found)); // it is not as his map thinks
    take.receiver = by_bob();
    take.onto_count = 7;
    auto const done = ask(take).reply;
    BOOST_REQUIRE_MESSAGE((done.result == EconomyResult::ok), done.detail);
    BOOST_REQUIRE(done.changes.at(0).items_added.item.size() == 1U);
    BOOST_TEST(done.changes.at(0).items_added.item.at(0).item_id == his);
    BOOST_TEST(done.changes.at(0).items_added.item.at(0).stack_count == 19);
    BOOST_TEST(all().contains(his));
    BOOST_TEST(!all().contains(cloth));
    take.receiver = by_bob();
    take.onto_count = 19;
    BOOST_TEST((ask(take).reply.result == EconomyResult::item_not_found)); // once
    BOOST_TEST(number("SELECT sum(stack_count) FROM item WHERE entry = 26") == 19);

    // One of another kind is not one to put it on.
    auto const other = ask(to_bob({hers(sword, 30)})).reply.record;
    at += 3600;
    msg::MailTakeItem const wrong{.key = 1, .receiver = by_bob(), .mail = other, .item = {from_db(sword), {msg::OwnerKind::mail, other, 0, 0}, 1},
        .to = {msg::OwnerKind::character, bob, 0, 23}, .onto = from_db(his), .onto_count = 19, .expire_in = day};
    BOOST_TEST((ask(wrong).reply.result == EconomyResult::slot_taken));
    BOOST_TEST(all().contains(sword));
}

BOOST_AUTO_TEST_CASE(a_letter_read_or_copied)
{
    auto const mail = ask(to_bob({hers(sword, 30)})).reply.record;
    at += 3600;
    auto const column = [&](std::string const& name) { return number(std::format("SELECT {} FROM mail WHERE mail_id = {}", name, mail)); };
    auto const end = column("expire_at");
    (void)ask(msg::MailRead{.key = 1, .receiver = by_bob(), .mail = mail, .keep = 40 * day});
    BOOST_TEST(column("expire_at") == end); // never longer
    (void)ask(msg::MailRead{.key = 1, .receiver = by_bob(), .mail = mail, .keep = 3 * day});
    BOOST_TEST(column("expire_at") == at + 3 * day);
    BOOST_TEST(column("is_read") == 1);
    BOOST_TEST(column("is_copied") == 0);
    BOOST_TEST((ask(msg::MailRead{.key = 1, .receiver = by_bob(), .mail = mail, .copied = true}).reply.result == EconomyResult::ok));
    BOOST_TEST((ask(msg::MailRead{.key = 1, .receiver = by_bob(), .mail = mail, .copied = true}).reply.result == EconomyResult::version_conflict));

    // Back with what is in it, it takes as long as it did to come.
    auto const back = ask(msg::MailReturn{.key = 1, .receiver = by_bob(), .mail = mail, .deliver_in = 3600, .own_deliver_in = 3600, .expire_in = day});
    BOOST_TEST(back.told.at(0).arrives_at == at + 3600);
}

BOOST_AUTO_TEST_CASE(thrown_away_with_what_is_in_it)
{
    auto const mail = ask(to_bob({hers(sword, 30)}, 100)).reply.record;
    at += 3600;
    BOOST_TEST((ask(msg::MailDelete{.key = 1, .receiver = by_bob(), .mail = mail}).reply.result == EconomyResult::version_conflict));
    auto const gone = ask(msg::MailDelete{.key = 1, .receiver = by_bob(), .mail = mail, .with_all = true}).reply;
    BOOST_REQUIRE_MESSAGE((gone.result == EconomyResult::ok), gone.detail);
    BOOST_TEST(gone.changes.at(0).money == 500U);
    BOOST_TEST(!all().contains(sword));
    BOOST_TEST(number("SELECT count(*) FROM mail") == 0);
    BOOST_TEST(number("SELECT count(*) FROM item_text") == 0);

    auto dear = to_bob({hers(cloth, 31, 12)});
    dear.cod = 5;
    auto const other = ask(dear).reply.record;
    at += 3600;
    BOOST_TEST((ask(msg::MailDelete{.key = 1, .receiver = by_bob(), .mail = other, .with_all = true}).reply.result == EconomyResult::version_conflict));
    BOOST_TEST(all().contains(cloth));
}

BOOST_AUTO_TEST_CASE(the_last_one_first_and_no_more_text_than_a_packet_holds)
{
    std::vector<std::uint64_t> sent;
    for (int i = 0; i < 6; ++i)
    {
        auto one = to_bob();
        one.own_deliver_in = one.deliver_in = 0;
        one.body = std::string(7000, static_cast<char>('a' + i));
        sent.push_back(ask(one).reply.record);
        ++at;
    }
    auto const plain = box();
    BOOST_REQUIRE(plain.mails.size() == 6U);
    BOOST_TEST(plain.mails.front().mail == sent.back());
    BOOST_TEST(plain.mails.back().mail == sent.front());
    BOOST_TEST(plain.mails.front().body.empty());
    auto const whole = box(true);
    BOOST_TEST(whole.mails.size() == 4U);
    BOOST_TEST(whole.total == 6U);
    BOOST_TEST(whole.mails.front().body == std::string(7000, 'f'));
}

BOOST_AUTO_TEST_CASE(whose_letters_wait)
{
    BOOST_TEST((mail_pending(*db, here, {bob, b}, at).value() == msg::MailSummary{}));
    (void)ask(to_bob());
    at += 4000;
    (void)ask(to_bob({hers(sword, 30)}));
    auto const now_ = mail_pending(*db, here, {bob, b}, at).value();
    BOOST_TEST(now_.unread == 1U);
    BOOST_TEST(now_.next_pending);
    BOOST_REQUIRE(now_.waiting.size() == 1U); // both are of Maria: the last one
    BOOST_TEST(now_.waiting.front().sender == maria);
    BOOST_TEST(now_.waiting.front().arrives_in > 0U);
    BOOST_TEST((mail_pending(*db, here, {bob, b + 1}, at).value() == msg::MailSummary{})); // who does not hold him
}

BOOST_AUTO_TEST_SUITE_END()
