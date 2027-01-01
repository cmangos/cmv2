// SPDX-License-Identifier: MIT
// The mail: sent, read, taken, returned, too old; what is refused; and never more money or things than there were.
#include "Bags.h"

#include "vault/db/Mail.h"

#include <algorithm>
#include <functional>

using namespace cm;
using namespace cm::vault;
using namespace cm::vault::test;
using msg::EconomyResult;

namespace
{

constexpr std::uint32_t day = 86'400;

// Maria has a sword (slot 30), a shield (31) and 10 000; Bob has 500.
struct Post : Bags
{
    std::int64_t sword = first;
    std::int64_t shield = first + 1;
    Seq m_seq = 2;
    Seq b_seq = 2;
    std::int64_t at = now;

    Post()
    {
        applied(of_maria(1, {item(sword, 30, 25), item(shield, 31, 26)}, 10'000));
        applied(of_bob(1, {}, 500));
    }

    template <class T>
    Acted ask(T const& wanted, MapOf const& map = here)
    {
        // As the writer does.
        auto const done = db->transaction([&] { return mail(*db, map, wanted, at); });
        BOOST_REQUIRE_MESSAGE(done, (done ? std::string{} : store::describe(done.error())));
        return *done;
    }
    template <class T>
    EconomyResult result(T const& wanted)
    {
        return ask(wanted).reply.result;
    }

    msg::EconomyParty by_maria() { return {maria, m, m_seq++}; }
    msg::EconomyParty by_bob() { return {bob, b, b_seq++}; }
    static msg::ItemExpected in_bags(std::uint32_t who, std::int64_t id, std::uint16_t slot, std::uint32_t count = 1)
    {
        return {from_db(id), {msg::OwnerKind::character, who, 0, slot}, count};
    }
    msg::MailSend send(std::uint32_t money, std::uint32_t cod = 0, std::vector<msg::ItemExpected> items = {}, std::string to = "bob")
    {
        msg::MailSend out;
        out.sender = by_maria();
        out.recipient = std::move(to);
        out.subject = "Hello";
        out.body = "A letter for you.";
        out.money = money;
        out.cod = cod;
        out.postage = 30;
        out.items = std::move(items);
        out.item_limit = 12;
        out.mailbox_limit = 100;
        out.expire_in = 30 * day;
        return out;
    }
    std::uint64_t sent(msg::MailSend const& wanted)
    {
        auto const done = ask(wanted);
        BOOST_REQUIRE_MESSAGE((done.reply.result == EconomyResult::ok), done.reply.detail);
        BOOST_REQUIRE(done.reply.record != 0U);
        return done.reply.record;
    }
    msg::MailTakeItem take(std::uint64_t mail, std::int64_t id, std::uint16_t rank, std::uint32_t cod = 0, std::uint16_t to = 40)
    {
        return {.receiver = by_bob(), .mail = mail, .item = {from_db(id), {msg::OwnerKind::mail, mail, 0, rank}, 1},
            .to = {msg::OwnerKind::character, bob, 0, to}, .cod = cod, .expire_in = 30 * day};
    }
    msg::MailTakeMoney take_money(std::uint64_t mail, std::uint32_t money) { return {.receiver = by_bob(), .mail = mail, .money = money}; }
    msg::MailReturn back(std::uint64_t mail) { return {.receiver = by_bob(), .mail = mail, .expire_in = 30 * day}; }
    msg::MailDelete gone(std::uint64_t mail) { return {.receiver = by_bob(), .mail = mail}; }

    msg::MailListReply box(std::uint32_t who, Epoch epoch, std::uint16_t limit = 50, MapOf const& map = here)
    {
        auto const out = mailbox(*db, map, {who, epoch, limit}, at).value();
        BOOST_TEST(link::encode(out).has_value());
        return out;
    }
    std::int64_t in(std::uint64_t mail, std::string const& column)
    {
        return db->scalar_int64("SELECT " + column + " FROM mail WHERE mail_id = ?", to_db(mail))->value_or(-1);
    }
    ItemPlace in_mail(std::uint64_t mail, std::int64_t rank) const { return {{HolderKind::mail, to_db(mail), 3}, 0, rank}; }
    // Every coin there is.
    std::int64_t coins()
    {
        std::int64_t sum = 0;
        for (auto const* const sql : {"SELECT money FROM character_progress", "SELECT money FROM mail"})
            BOOST_REQUIRE(store::each_row(db->query(sql), [&](store::Statement const& row) { sum += row.int64(0); }).has_value());
        return sum;
    }
    ItemPlace at_bob(std::int64_t slot) const { return {{HolderKind::character, bob, 3}, 0, slot}; }
    ItemPlace at_maria(std::int64_t slot) const { return {{HolderKind::character, maria, 3}, 0, slot}; }
    Seq last_of(std::uint32_t who) { return lease(who).last_seq; }
};

} // namespace

BOOST_FIXTURE_TEST_SUITE(letters, Post)

BOOST_AUTO_TEST_CASE(sent_listed_taken_and_deleted_once)
{
    auto const start = coins();
    auto const things = count("item");
    auto const done = ask(send(1200, 0, {in_bags(maria, sword, 30)}));
    BOOST_REQUIRE_MESSAGE((done.reply.result == EconomyResult::ok), done.reply.detail);
    auto const mail = done.reply.record;
    BOOST_REQUIRE(done.reply.changes.size() == 1U);
    BOOST_TEST(done.reply.changes[0].character == maria);
    BOOST_TEST(done.reply.changes[0].money == 10'000U - 1200U - 30U);
    BOOST_TEST((done.reply.changes[0].items_removed == std::vector{from_db(sword)}));
    BOOST_TEST(done.reply.changes[0].items_added.empty());
    BOOST_TEST((done.told == std::vector{Told{bob, to_db(mail), maria, at}}));
    BOOST_TEST((place(sword) == in_mail(mail, 0)));
    BOOST_TEST(coins() == start - 30);

    auto const seen = box(bob, b);
    BOOST_REQUIRE((seen.result == msg::MailListResult::ok));
    BOOST_REQUIRE(seen.mails.size() == 1U);
    BOOST_TEST(seen.total == 1U);
    auto const& letter = seen.mails[0];
    BOOST_TEST(letter.mail == mail);
    BOOST_TEST(letter.money == 1200U);
    BOOST_TEST(letter.sender == maria);
    BOOST_TEST(letter.subject == "Hello");
    BOOST_TEST(letter.stationery == 41);
    BOOST_TEST(letter.expire_in == 30 * day);
    BOOST_TEST((!letter.read && !letter.returned && !letter.copied && !letter.cod_payment));
    BOOST_REQUIRE(letter.items.item.size() == 1U);
    BOOST_TEST(letter.items.item[0].item_id == sword);
    BOOST_TEST(letter.items.item[0].slot == 0);
    auto const text = to_db(letter.text);
    BOOST_TEST((item_text(*db, 3, text).value() == msg::ItemTextReply{true, "A letter for you."}));
    BOOST_TEST(!item_text(*db, 2, text)->found); // of another realm
    BOOST_TEST(!item_text(*db, 3, text + 1)->found);
    BOOST_TEST(box(maria, m).total == 0U);
    // Only who holds him reads it.
    BOOST_TEST((box(bob, b, 50, there).result == msg::MailListResult::not_holder));
    BOOST_TEST((box(bob, b + 1).result == msg::MailListResult::not_holder));
    BOOST_TEST((box(bob, b - 1).result == msg::MailListResult::stale_epoch));
    BOOST_TEST((box(999, 1).result == msg::MailListResult::not_found));

    // Each thing once; not thrown away while there is something in it.
    auto const paid = ask(take_money(mail, 1200));
    BOOST_REQUIRE((paid.reply.result == EconomyResult::ok));
    BOOST_TEST(paid.reply.changes[0].money == 1700U);
    BOOST_TEST((result(take_money(mail, 1200)) == EconomyResult::version_conflict));
    BOOST_TEST(money(bob) == 1700);
    BOOST_TEST((result(gone(mail)) == EconomyResult::version_conflict));
    auto const taken_out = ask(take(mail, sword, 0, 0, 41));
    BOOST_REQUIRE_MESSAGE((taken_out.reply.result == EconomyResult::ok), taken_out.reply.detail);
    BOOST_REQUIRE(taken_out.reply.changes[0].items_added.item.size() == 1U);
    BOOST_TEST(taken_out.reply.changes[0].items_added.item[0].slot == 41);
    BOOST_TEST(taken_out.reply.changes[0].items_removed.empty());
    BOOST_TEST((place(sword) == at_bob(41)));
    BOOST_TEST((result(take(mail, sword, 0, 0, 42)) == EconomyResult::item_not_found));

    BOOST_TEST(mail_summary(*db, bob, at)->unread == 1U);
    BOOST_TEST((result(msg::MailRead{.receiver = by_bob(), .mail = mail}) == EconomyResult::ok));
    BOOST_TEST(mail_summary(*db, bob, at)->unread == 0U);
    BOOST_TEST(box(bob, b).mails[0].read);
    BOOST_TEST((result(gone(mail)) == EconomyResult::ok));
    BOOST_TEST((result(gone(mail)) == EconomyResult::version_conflict));
    for (auto const* const table : {"mail", "item_text"})
        BOOST_TEST(count(table) == 0, table);
    BOOST_TEST(db->scalar_int64("SELECT count(*) FROM item_holder WHERE holder_kind = 2")->value_or(-1) == 0);
    BOOST_TEST(coins() == start - 30);
    BOOST_TEST(count("item") == things);
}

// What belongs to an item goes with it, and comes back in the answer.
BOOST_AUTO_TEST_CASE(an_item_travels_whole)
{
    auto enchanted = of_maria(m_seq++, {}, 10'000);
    enchanted.difference.changes.item_enchantment = {{{sword}}, {{sword, 0, 2667, 0, 0}, {sword, 1, 368, 0, 0}}};
    enchanted.difference.changes.item_gift.put = {{shield, 77, 1}};
    applied(enchanted);
    auto const mail = sent(send(0, 0, {in_bags(maria, shield, 31), in_bags(maria, sword, 30)}));
    auto const letter = box(bob, b).mails.at(0);
    BOOST_TEST(letter.items.item_enchantment.size() == 2U);
    BOOST_TEST((place(shield) == in_mail(mail, 0)));
    BOOST_TEST((place(sword) == in_mail(mail, 1)));
    auto const answer = ask(take(mail, sword, 1));
    auto const& added = answer.reply.changes.at(0).items_added;
    BOOST_TEST(added.item.size() == 1U);
    BOOST_TEST(added.item_enchantment.size() == 2U);
    BOOST_TEST(added.item_gift.empty());
    BOOST_TEST((of(bob) == added));
}

BOOST_AUTO_TEST_CASE(cash_on_delivery_is_paid_with_the_item_or_not_at_all)
{
    auto const mail = sent(send(0, 2500, {in_bags(maria, sword, 30), in_bags(maria, shield, 31)}));
    BOOST_TEST(money(maria) == 10'000 - 30); // the price comes later, from him

    BOOST_TEST((result(take(mail, sword, 0, 0)) == EconomyResult::version_conflict)); // he was not shown the price
    BOOST_TEST((result(take(mail, sword, 1, 2500)) == EconomyResult::item_not_found));
    BOOST_TEST((result(take(mail, sword, 0, 2500)) == EconomyResult::not_enough_money));
    BOOST_TEST(count("mail") == 1);
    BOOST_TEST(money(bob) == 500);
    BOOST_TEST((place(sword) == in_mail(mail, 0)));

    applied(of_bob(b_seq++, {item(first + 5, 40)}, 5000));
    auto const rich = coins();
    BOOST_TEST((result(take(mail, sword, 0, 2500, 40)) == EconomyResult::slot_taken)); // nothing is paid either
    BOOST_TEST(money(bob) == 5000);
    BOOST_TEST(in(mail, "cod") == 2500);
    auto const paid = ask(take(mail, sword, 0, 2500, 41));
    BOOST_REQUIRE_MESSAGE((paid.reply.result == EconomyResult::ok), paid.reply.detail);
    BOOST_TEST(paid.reply.changes[0].money == 2500U);
    BOOST_TEST(in(mail, "cod") == 0);
    auto const payment = box(maria, m).mails.at(0);
    BOOST_TEST(payment.money == 2500U);
    BOOST_TEST(payment.cod_payment);
    BOOST_TEST(payment.sender == bob);
    BOOST_TEST(payment.subject == "Hello");
    BOOST_TEST((paid.told == std::vector{Told{maria, to_db(payment.mail), bob, at}}));
    BOOST_TEST(coins() == rich);
    // The second one is free now. Her payment does not go back to him.
    BOOST_TEST((result(take(mail, shield, 1, 2500, 42)) == EconomyResult::version_conflict));
    BOOST_TEST((result(take(mail, shield, 1, 0, 42)) == EconomyResult::ok));
    BOOST_TEST((result(msg::MailReturn{.receiver = by_maria(), .mail = payment.mail}) == EconomyResult::invalid));
    BOOST_TEST(coins() == rich);
}

BOOST_AUTO_TEST_CASE(what_went_back_is_not_taken_by_who_had_it)
{
    auto letter = send(700, 900, {in_bags(maria, sword, 30)});
    letter.stationery = 61; // a game master's
    auto const mail = sent(letter);
    BOOST_TEST(box(bob, b).mails.at(0).stationery == 61);
    BOOST_REQUIRE((result(msg::MailRead{.receiver = by_bob(), .mail = mail}) == EconomyResult::ok));
    at += 100;
    auto const returned = ask(back(mail));
    BOOST_REQUIRE_MESSAGE((returned.reply.result == EconomyResult::ok), returned.reply.detail);
    BOOST_TEST((returned.told == std::vector{Told{maria, to_db(mail), bob, at}}));
    // The same letter, hers now, with all that was in it, and nothing to pay.
    auto const hers = box(maria, m).mails.at(0);
    BOOST_TEST(hers.mail == mail);
    BOOST_TEST(hers.returned);
    BOOST_TEST(hers.stationery == 41); // the clients would say that it comes from the company
    BOOST_TEST(!hers.read);
    BOOST_TEST(hers.cod == 0U);
    BOOST_TEST(hers.money == 700U);
    BOOST_TEST(hers.sender == bob);
    BOOST_TEST(hers.items.item.size() == 1U);
    BOOST_TEST(hers.expire_in == 30 * day);
    // What his map asks from what it showed him before.
    BOOST_TEST((result(take(mail, sword, 0, 900)) == EconomyResult::version_conflict));
    BOOST_TEST((result(take_money(mail, 700)) == EconomyResult::version_conflict));
    BOOST_TEST((result(back(mail)) == EconomyResult::version_conflict));
    BOOST_TEST((result(gone(mail)) == EconomyResult::version_conflict));
    BOOST_TEST(money(bob) == 500);
    // Once only.
    BOOST_TEST((result(msg::MailReturn{.receiver = by_maria(), .mail = mail}) == EconomyResult::invalid));
    BOOST_TEST((result(msg::MailTakeMoney{.receiver = by_maria(), .mail = mail, .money = 700}) == EconomyResult::ok));
    BOOST_TEST(money(maria) == 10'000 - 30);
}

BOOST_AUTO_TEST_CASE(what_is_refused_takes_its_number_and_nothing_else)
{
    auto const start = coins();
    auto const before = all();
    BOOST_TEST((result(send(10, 0, {}, "nobody")) == EconomyResult::recipient_not_found));
    BOOST_TEST((result(send(10, 0, {}, "")) == EconomyResult::recipient_not_found));
    BOOST_TEST((result(send(10, 0, {in_bags(maria, sword, 30)}, "MARIA")) == EconomyResult::invalid)); // oneself
    auto too_many = send(10, 0, {in_bags(maria, sword, 30), in_bags(maria, shield, 31)});
    too_many.item_limit = 1;
    BOOST_TEST((result(too_many) == EconomyResult::invalid));
    BOOST_TEST((result(send(9'971)) == EconomyResult::not_enough_money)); // with the postage
    BOOST_TEST((result(send(0, 0, {in_bags(maria, sword, 31)})) == EconomyResult::item_not_found));
    BOOST_TEST((result(send(0, 0, {in_bags(maria, sword, 30, 2)})) == EconomyResult::item_not_found));
    BOOST_TEST((result(send(0, 0, {in_bags(maria, 999, 30)})) == EconomyResult::item_not_found));
    BOOST_TEST((result(send(0, 0, {in_bags(maria, sword, 30), in_bags(maria, sword, 30)})) == EconomyResult::invalid)); // the same twice
    BOOST_TEST(count("mail") == 0);
    BOOST_TEST(count("item_text") == 0);
    BOOST_TEST(coins() == start);
    BOOST_TEST((all() == before));
    BOOST_TEST(last_of(maria) == m_seq - 1);
    BOOST_TEST(!lease(maria).set_aside); // a refusal is no fault

    auto one_only = send(10);
    one_only.mailbox_limit = 1;
    BOOST_TEST((result(one_only) == EconomyResult::ok));
    auto full = send(10);
    full.mailbox_limit = 1;
    BOOST_TEST((result(full) == EconomyResult::mailbox_full));
    BOOST_TEST((result(send(9'930)) == EconomyResult::ok)); // to the last coin
    BOOST_TEST(money(maria) == 0);

    // His things are not hers to send.
    applied(of_bob(b_seq++, {item(first + 5, 40), item(first + 6, 19, 4500), item(first + 7, 0, 30, 1, first + 6)}, 500));
    BOOST_TEST((result(send(0, 0, {in_bags(bob, first + 5, 40)})) == EconomyResult::invalid));
    // Nor a bag with something in it.
    msg::MailSend bag = send(0, 0, {in_bags(bob, first + 6, 19)}, "maria");
    --m_seq;
    bag.sender = by_bob();
    bag.postage = 0;
    auto const with_things = ask(bag);
    BOOST_TEST((with_things.reply.result == EconomyResult::invalid));
    BOOST_TEST(with_things.reply.detail.contains("something in it"), with_things.reply.detail);
    BOOST_TEST((place(first + 6) == at_bob(19)));
    // Deleted, he has no name any more.
    auto const carl = guid(make("Carl", 3, 9));
    BOOST_REQUIRE(delete_character(*db, news, 3, carl, now).has_value());
    BOOST_TEST((result(send(0, 0, {}, "Carl")) == EconomyResult::recipient_not_found));
    make("Zoe", 2);
    BOOST_TEST((result(send(0, 0, {}, "Zoe")) == EconomyResult::recipient_not_found)); // of another realm
}

BOOST_AUTO_TEST_CASE(where_an_item_may_go)
{
    applied(of_bob(b_seq++, {item(first + 6, 19, 4500), item(first + 7, 0, 30, 1, first + 6)}, 500));
    auto const mail = sent(send(0, 0, {in_bags(maria, sword, 30)}));
    auto const into = [&](msg::ItemLocation to) {
        auto wanted = take(mail, sword, 0);
        wanted.to = to;
        return result(wanted);
    };
    constexpr auto character = msg::OwnerKind::character;
    BOOST_TEST((into({character, maria, 0, 40}) == EconomyResult::invalid));
    BOOST_TEST((into({msg::OwnerKind::auction, bob, 0, 40}) == EconomyResult::invalid));
    BOOST_TEST((into({character, bob, from_db(first + 7), 0}) == EconomyResult::invalid)); // itself in a bag
    BOOST_TEST((into({character, bob, from_db(shield), 0}) == EconomyResult::invalid));    // hers
    BOOST_TEST((into({character, bob, 999, 0}) == EconomyResult::invalid));
    BOOST_TEST((into({character, bob, from_db(first + 6), 0}) == EconomyResult::slot_taken));
    BOOST_TEST((place(sword) == in_mail(mail, 0)));
    BOOST_TEST((into({character, bob, from_db(first + 6), 1}) == EconomyResult::ok));
    BOOST_TEST((place(sword) == ItemPlace{{HolderKind::character, bob, 3}, first + 6, 1}));

    // From another mail than the one it names, or from his own bags.
    auto const other = sent(send(0, 0, {in_bags(maria, shield, 31)}));
    auto wrong = take(mail, shield, 0);
    wrong.item.location.owner = other;
    BOOST_TEST((result(wrong) == EconomyResult::invalid));
    BOOST_TEST((place(shield) == in_mail(other, 0)));
}

BOOST_AUTO_TEST_CASE(one_that_arrives_later)
{
    auto later = send(50, 0, {in_bags(maria, sword, 30)});
    later.deliver_in = 3600;
    auto const on_its_way = ask(later);
    BOOST_TEST((on_its_way.told == std::vector{Told{bob, to_db(on_its_way.reply.record), maria, at + 3600}}));
    (void)sent(send(60));
    auto const seen = box(bob, b);
    BOOST_TEST(seen.mails.size() == 1U);
    BOOST_TEST(seen.total == 1U);
    BOOST_TEST(seen.later == 1U);
    BOOST_TEST(seen.next_in == 3600U);
    auto const image = loaded(bob, b).image.mail;
    BOOST_TEST((image == msg::MailSummary{.unread = 1, .next_pending = true, .next_in = 3600}));
    BOOST_TEST((result(take(on_its_way.reply.record, sword, 0)) == EconomyResult::version_conflict)); // not yet
    BOOST_TEST((result(back(on_its_way.reply.record)) == EconomyResult::version_conflict));

    at += 3600;
    BOOST_TEST(box(bob, b).mails.size() == 2U);
    BOOST_TEST(box(bob, b).mails[0].money == 50U); // the last that arrived
    BOOST_TEST(box(bob, b).later == 0U);
    BOOST_TEST(box(bob, b, 1).mails.size() == 1U);
    BOOST_TEST(box(bob, b, 1).total == 2U);
    BOOST_TEST((mail_summary(*db, bob, at).value() == msg::MailSummary{.unread = 2}));
    BOOST_TEST((result(take(on_its_way.reply.record, sword, 0)) == EconomyResult::ok));
}

BOOST_AUTO_TEST_CASE(a_text_that_an_item_names_stays)
{
    auto const mail = sent(send(0));
    auto const text = to_db(box(bob, b).mails[0].text);
    auto copy = item(first + 5, 40);
    copy.text_id = text;
    applied(of_bob(b_seq++, {copy}, 500));
    BOOST_TEST((result(gone(mail)) == EconomyResult::ok));
    BOOST_TEST(item_text(*db, 3, text)->found);
    // A letter with nothing written in it has none.
    auto empty = send(0);
    empty.body.clear();
    auto const other = sent(empty);
    BOOST_TEST(box(bob, b).mails.at(0).text == 0U);
    BOOST_TEST((result(gone(other)) == EconomyResult::ok));
    BOOST_TEST(count("item_text") == 1);
    // One with money in it, and nothing else, is not thrown away either.
    auto const rich = sent(send(5));
    BOOST_TEST((result(gone(rich)) == EconomyResult::version_conflict));
    BOOST_TEST(in(rich, "money") == 5);
}

BOOST_AUTO_TEST_CASE(who_sent_it_is_gone)
{
    auto const mail = sent(send(100, 200, {in_bags(maria, sword, 30)}));
    auto last = of_maria(m_seq++, {}, money(maria));
    last.difference.release = true;
    applied(last);
    BOOST_REQUIRE(delete_character(*db, news, 3, maria, now).has_value());
    BOOST_TEST((result(back(mail)) == EconomyResult::recipient_not_found));
    // He may keep it; what he pays waits for her, who may be given back.
    BOOST_TEST((result(take(mail, sword, 0, 200)) == EconomyResult::ok));
    BOOST_TEST(db->scalar_int64("SELECT money FROM mail WHERE receiver_id = ?", maria)->value_or(0) == 200);
}

BOOST_AUTO_TEST_CASE(too_old_it_goes_back_once_then_it_is_gone)
{
    auto const start = coins();
    auto const with_all = sent(send(300, 400, {in_bags(maria, sword, 30)}));
    auto const with_money = sent(send(500));
    auto const empty = sent(send(0));
    auto younger = send(1);
    younger.expire_in = 31 * day;
    auto const stays = sent(younger);
    BOOST_TEST(!some_are_too_old(*db, 3, at).value());
    at += 30 * day - 1;
    BOOST_TEST(!some_are_too_old(*db, 3, at).value());
    ++at;
    BOOST_TEST(some_are_too_old(*db, 3, at).value());
    BOOST_TEST(!some_are_too_old(*db, 2, at).value());
    auto const elsewhere = clear_too_old(*db, 2, at).value(); // the realms of a database are apart
    BOOST_TEST(elsewhere.returned + elsewhere.gone == 0U);
    auto const first_time = clear_too_old(*db, 3, at).value();
    BOOST_TEST(first_time.returned == 2U);
    BOOST_TEST(first_time.gone == 1U);
    BOOST_TEST(!first_time.more);
    BOOST_TEST((first_time.told == std::vector{Told{maria, to_db(with_all), bob, at}, Told{maria, to_db(with_money), bob, at}}));
    BOOST_TEST(in(empty, "mail_id") == -1);
    BOOST_TEST(in(with_all, "cod") == 0);
    BOOST_TEST(in(with_all, "expire_at") == at + 30 * day);
    BOOST_TEST(box(bob, b).mails.at(0).mail == stays);
    BOOST_TEST(box(maria, m).total == 2U);
    BOOST_TEST(coins() == start - 4 * 30);
    BOOST_TEST(clear_too_old(*db, 3, at)->returned == 0U);

    // Nobody took it there either: gone, and what was in it.
    at += 30 * day;
    auto const second_time = clear_too_old(*db, 3, at).value();
    BOOST_TEST(second_time.gone == 2U);
    BOOST_TEST(second_time.returned == 1U); // the younger one
    BOOST_TEST(second_time.told.size() == 1U);
    BOOST_TEST(!place(sword));
    BOOST_TEST((place(shield) == at_maria(31)));
    BOOST_TEST(coins() == start - 4 * 30 - 800);
    BOOST_TEST(count("item_text") == 1);
    BOOST_TEST(db->scalar_int64("SELECT count(*) FROM item_holder WHERE holder_kind = 2")->value_or(-1) == 1);
}

BOOST_AUTO_TEST_CASE(too_old_a_few_at_a_time)
{
    for (int i = 0; i < 5; ++i)
    {
        auto one = send(1);
        one.expire_in = i == 4 ? 0 : day; // one that never was there for long goes back for a day at least
        (void)sent(one);
    }
    at += day;
    auto const one = clear_too_old(*db, 3, at, {}, 2).value();
    BOOST_TEST(one.more);
    BOOST_TEST(clear_too_old(*db, 3, at, one.last, 2)->more);
    auto const last = clear_too_old(*db, 3, at, {}, 2).value(); // what is done is not there any more
    BOOST_TEST(!last.more);
    BOOST_TEST(last.returned == 1U);
    BOOST_TEST(!some_are_too_old(*db, 3, at).value());
    BOOST_TEST(box(maria, m).total == 5U);
}

// Nobody is left to take it back, and something the database knows still needs it: it stays, is named, and the others go.
BOOST_AUTO_TEST_CASE(too_old_and_damaged_it_holds_up_nobody)
{
    auto const damaged = sent(send(300, 0, {in_bags(maria, sword, 30)}));
    auto const good = sent(send(500));
    auto const empty = sent(send(0));
    BOOST_REQUIRE(db->exec("UPDATE mail SET sender_character_id = 999999 WHERE mail_id = ?", to_db(damaged)).value() == 1);
    BOOST_REQUIRE(db->exec("CREATE TABLE needs_it (mail_id BIGINT NOT NULL, FOREIGN KEY (mail_id) REFERENCES mail (mail_id))").has_value());
    BOOST_REQUIRE(db->exec("INSERT INTO needs_it (mail_id) VALUES (?)", to_db(damaged)).has_value());
    at += 30 * day;
    auto const start = coins();
    auto const first_time = clear_too_old(*db, 3, at, {}, 1).value();
    BOOST_TEST(first_time.more);
    BOOST_TEST(first_time.returned + first_time.gone == 0U);
    BOOST_REQUIRE(first_time.damaged.size() == 1U);
    BOOST_TEST(first_time.damaged[0].id == to_db(damaged));
    BOOST_TEST(!first_time.damaged[0].why.empty());
    auto const others = db->transaction([&] { return clear_too_old(*db, 3, at, first_time.last); }).value(); // as the writer does
    BOOST_TEST(others.returned == 1U);
    BOOST_TEST(others.gone == 1U);
    BOOST_TEST(others.damaged.empty());
    BOOST_TEST(in(good, "receiver_id") == maria);
    BOOST_TEST(in(empty, "mail_id") == -1);
    BOOST_TEST(in(damaged, "receiver_id") == bob);
    BOOST_TEST(in(damaged, "money") == 300);
    BOOST_TEST((place(sword)->holder.kind == HolderKind::mail));
    BOOST_TEST(coins() == start);
}

// --- What every action goes through ---

BOOST_AUTO_TEST_CASE(numbers_of_actions)
{
    auto wanted = send(10);
    wanted.sender.seq = 5;
    auto answer = ask(wanted).reply;
    BOOST_TEST((answer.result == EconomyResult::gap));
    BOOST_TEST(answer.culprit == maria);
    BOOST_TEST(answer.last_applied == 1U);
    wanted.sender.seq = 2;
    BOOST_TEST((result(wanted) == EconomyResult::gap)); // the whole of her first
    applied(whole(maria, m, 3, 50)); // which destroys what it does not list
    BOOST_TEST(!place(sword));
    wanted.sender.seq = 4;
    BOOST_TEST((result(wanted) == EconomyResult::ok));
    // Applied, and its answer is not known any more: the map cannot tell what she has. It drops her.
    answer = ask(wanted).reply;
    BOOST_TEST((answer.result == EconomyResult::stale_epoch));
    BOOST_TEST(answer.culprit == maria);
    BOOST_TEST(count("mail") == 1);
    BOOST_TEST(money(maria) == 10);

    wanted.sender.seq = 5;
    BOOST_TEST((ask(wanted, there).reply.result == EconomyResult::not_holder));
    ++wanted.sender.epoch;
    BOOST_TEST((result(wanted) == EconomyResult::unavailable));
    --wanted.sender.epoch;
    BOOST_REQUIRE(set_aside(*db, maria, "a test", now).has_value());
    answer = ask(wanted).reply;
    BOOST_TEST((answer.result == EconomyResult::invalid));
    BOOST_TEST(answer.culprit == maria);
    BOOST_REQUIRE(put_back(*db, 3, maria).has_value());
    (void)taken(maria, there);
    BOOST_TEST((result(wanted) == EconomyResult::stale_epoch));
    BOOST_TEST(count("mail") == 1);
}

BOOST_AUTO_TEST_CASE(money_that_does_not_add_up_is_not_kept)
{
    auto const mail = sent(send(100));
    auto const start = coins();
    auto const attempt = [&](std::function<cm::expected<Effects, Refused>(store::Database&, Acting const&)> work) {
        Action action;
        action.by = by_bob();
        action.mail = to_db(mail);
        action.work = std::move(work);
        auto const done = db->transaction([&] { return act(*db, here, action, at); });
        BOOST_REQUIRE(done.has_value());
        BOOST_TEST(last_of(bob) == b_seq - 1);
        return done->reply;
    };
    using Work = cm::expected<Effects, Refused>;
    auto answer = attempt([](store::Database&, Acting const&) { return Work{Effects{.money = 100, .moves = {}, .mails = {}, .told = {}}}; }); // and the mail keeps it
    BOOST_TEST((answer.result == EconomyResult::invalid));
    BOOST_TEST(answer.detail.contains("went from 600 to 700"), answer.detail);
    answer = attempt([](store::Database&, Acting const&) { return Work{Effects{.money = -10, .price = 9, .moves = {}, .mails = {}, .told = {}}}; });
    BOOST_TEST((answer.result == EconomyResult::invalid));
    answer = attempt([](store::Database& on, Acting const&) {
        BOOST_REQUIRE(on.exec("UPDATE mail SET money = 0").has_value());
        return Work{Effects{}};
    });
    BOOST_TEST((answer.result == EconomyResult::invalid));
    answer = attempt([](store::Database&, Acting const&) { return Work{Effects{.money = msg::max_money, .moves = {}, .mails = {}, .told = {}}}; });
    BOOST_TEST((answer.result == EconomyResult::too_much_money));
    BOOST_TEST(coins() == start);
    answer = attempt([](store::Database&, Acting const&) { return Work{Effects{.money = -10, .price = 10, .moves = {}, .mails = {}, .told = {}}}; });
    BOOST_TEST((answer.result == EconomyResult::ok));
    BOOST_TEST(answer.changes.at(0).money == 490U);
    // The disk's own failure: not even the number is taken.
    Action broken;
    broken.by = by_bob();
    broken.work = [](store::Database&, Acting const&) { return Work{cm::unexpected(Refused{.error = store::Error{store::ErrorKind::io, 0, "gone"}, .result = {}, .why = {}})}; };
    BOOST_TEST(!db->transaction([&] { return act(*db, here, broken, at); }).has_value());
    BOOST_TEST(last_of(bob) == b_seq - 2);
}

BOOST_AUTO_TEST_SUITE_END()
