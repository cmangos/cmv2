// SPDX-License-Identifier: MIT
// The auction house: posted, bid on, bought out, cancelled, over; what is refused; and never more money or things than there were, nor
// less, but for what the house keeps.
#include "Bags.h"

#include "vault/db/Auctions.h"
#include "vault/db/Mail.h"

#include <algorithm>
#include <format>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace cm;
using namespace cm::vault;
using namespace cm::vault::test;
using msg::EconomyResult;
using msg::NoticeKind;

namespace
{

constexpr std::uint32_t hour = 3600;
constexpr std::uint32_t month = 30 * 24 * hour;

// Maria sells: a sword (slot 30), a shield (31), and 10 000. Bob and Cid have 20 000 each, Cid on another map.
struct House : Bags
{
    std::uint32_t cid = guid(make("Cid", 3, 9));
    std::int64_t sword = first;
    std::int64_t shield = first + 1;
    std::int64_t at = now;
    std::uint64_t key = 0;
    std::map<std::uint32_t, Epoch> epochs{{maria, m}, {bob, b}, {cid, taken(cid, there)}};
    std::map<std::uint32_t, Seq> seqs{{maria, 2}, {bob, 2}, {cid, 2}};
    std::int64_t kept = 0; // by the house, for good

    House()
    {
        applied(of_maria(1, {item(sword, 30, 25), item(shield, 31, 26, 5)}, 10'000));
        applied(of_bob(1, {}, 20'000));
        BOOST_REQUIRE((one(write(cid, epochs[cid], 1, 20'000), there).verdict == Verdict::applied));
    }

    template <class T>
    Acted ask(T const& wanted, MapOf const& map = here)
    {
        auto const done = db->transaction([&] { return auction(*db, map, wanted, at); }); // as the writer does
        BOOST_REQUIRE_MESSAGE(done, (done ? std::string{} : store::describe(done.error())));
        return *done;
    }
    msg::EconomyParty party(std::uint32_t who) { return {who, epochs[who], seqs[who]++}; }
    MapOf const& map_of(std::uint32_t who) const { return who == cid ? there : here; }

    msg::AuctionPost posting(std::int64_t id, std::uint16_t slot, std::uint32_t start, std::uint32_t buyout, std::uint32_t duration = hour, std::uint32_t delay = 0)
    {
        return {.key = ++key, .seller = party(maria), .house = msg::AuctionHouse::alliance,
            .item = {from_db(id), {msg::OwnerKind::character, maria, 0, slot}, id == shield ? 5U : 1U}, .start_bid = start, .buyout = buyout, .duration = duration,
            .deposit = 100, .cut_permille = 50, .money_delay = delay, .mail_expire_in = month};
    }
    std::uint64_t posted(msg::AuctionPost const& wanted)
    {
        auto const done = ask(wanted);
        BOOST_REQUIRE_MESSAGE((done.reply.result == EconomyResult::ok), done.reply.detail);
        return done.reply.record;
    }
    msg::AuctionBid bidding(std::uint32_t who, std::uint64_t which, std::uint32_t version, std::uint32_t amount)
    {
        return {.key = ++key, .bidder = party(who), .house = msg::AuctionHouse::alliance, .auction = which, .version = version, .amount = amount};
    }
    Acted bid(std::uint32_t who, std::uint64_t which, std::uint32_t version, std::uint32_t amount) { return ask(bidding(who, which, version, amount), map_of(who)); }
    Acted buy(std::uint32_t who, std::uint64_t which, std::uint32_t version, std::uint32_t price)
    {
        return ask(msg::AuctionBuyout{.key = ++key, .buyer = party(who), .house = msg::AuctionHouse::alliance, .auction = which, .version = version, .price = price}, map_of(who));
    }
    Acted cancel(std::uint32_t who, std::uint64_t which, std::uint32_t version)
    {
        return ask(msg::AuctionCancel{.key = ++key, .seller = party(who), .auction = which, .version = version}, map_of(who));
    }
    AuctionsOver end(std::int64_t limit = 100, LookedAt const& after = {})
    {
        auto const done = db->transaction([&] { return end_auctions(*db, 3, at, after, limit); });
        BOOST_REQUIRE_MESSAGE(done, (done ? std::string{} : store::describe(done.error())));
        return *done;
    }
    template <class T>
    msg::AuctionListReply list(std::uint32_t who)
    {
        auto const out = auctions_of(*db, map_of(who), T{who, epochs[who]}, at).value();
        BOOST_TEST(link::encode(out).has_value());
        return out;
    }

    // Every coin: in the purses, the letters, the auctions, and what the house kept.
    std::int64_t coins()
    {
        auto sum = kept;
        for (auto const* const sql : {"SELECT money FROM character_progress", "SELECT money FROM mail", "SELECT deposit + current_bid FROM auction"})
            BOOST_REQUIRE(store::each_row(db->query(sql), [&](store::Statement const& row) { sum += row.int64(0); }).has_value());
        return sum;
    }
    // The money of the letters somebody has or will have.
    std::int64_t by_mail(std::uint32_t who) { return db->scalar_int64("SELECT COALESCE(SUM(money), 0) FROM mail WHERE receiver_id = ?", who).value().value_or(0); }
    // Who has the letter this item is in; 0: it is in none.
    std::int64_t mailed_to(std::int64_t id)
    {
        auto const it = place(id);
        BOOST_REQUIRE(it.has_value());
        BOOST_TEST(it->container == 0);
        BOOST_TEST(it->slot == 0);
        return it->holder.kind == HolderKind::mail ? db->scalar_int64("SELECT receiver_id FROM mail WHERE mail_id = ?", it->holder.id).value().value_or(0) : 0;
    }
    std::set<std::string> subjects(std::uint32_t who)
    {
        std::set<std::string> out;
        BOOST_REQUIRE(store::each_row(db->query("SELECT subject FROM mail WHERE receiver_id = ?", who), [&](store::Statement const& row) { out.insert(row.text(0)); }).has_value());
        return out;
    }
    static std::multiset<std::pair<std::uint32_t, NoticeKind>> who_is_told(std::vector<Told> const& told)
    {
        std::multiset<std::pair<std::uint32_t, NoticeKind>> out;
        for (auto const& one : told)
            out.emplace(one.character, one.kind);
        return out;
    }
};

using Kinds = std::multiset<std::pair<std::uint32_t, NoticeKind>>;

} // namespace

BOOST_FIXTURE_TEST_SUITE(auctions, House)

BOOST_AUTO_TEST_CASE(posted_outbid_and_bought_out)
{
    auto const start = coins();
    auto const done = ask(posting(sword, 30, 1000, 5000));
    BOOST_REQUIRE_MESSAGE((done.reply.result == EconomyResult::ok), done.reply.detail);
    auto const lot = done.reply.record;
    BOOST_REQUIRE(done.reply.changes.size() == 1U);
    BOOST_TEST(done.reply.changes[0].money == 9'900U); // the deposit
    BOOST_TEST((done.reply.changes[0].items_removed == std::vector{from_db(sword)}));
    BOOST_TEST((place(sword) == ItemPlace{{HolderKind::auction, to_db(lot), 3}, 0, 0}));
    BOOST_TEST(coins() == start);
    BOOST_TEST(done.told.empty());

    auto const first_bid = bid(bob, lot, 0, 1200);
    BOOST_REQUIRE_MESSAGE((first_bid.reply.result == EconomyResult::ok), first_bid.reply.detail);
    BOOST_TEST(first_bid.reply.changes[0].money == 18'800U);
    BOOST_TEST(first_bid.told.empty());
    // Cid saw it before that: his money never left.
    BOOST_TEST((bid(cid, lot, 0, 1500).reply.result == EconomyResult::version_conflict));
    BOOST_TEST(money(cid) == 20'000);
    auto const second = bid(cid, lot, 1, 1500);
    BOOST_REQUIRE_MESSAGE((second.reply.result == EconomyResult::ok), second.reply.detail);
    BOOST_TEST(by_mail(bob) == 1200);
    BOOST_REQUIRE(second.told.size() == 2U);
    BOOST_TEST((second.told[0] == Told{bob, to_db(lot), cid, at, NoticeKind::auction_outbid, 1500, 25}));
    BOOST_TEST((second.told[1].kind == NoticeKind::new_mail));
    BOOST_TEST(second.told[1].character == bob);
    BOOST_TEST(coins() == start);
    // Cid raises his own: the difference only, and no letter.
    auto const raised = bid(cid, lot, 2, 1600);
    BOOST_TEST(raised.reply.changes.at(0).money == 18'400U);
    BOOST_TEST(raised.told.empty());
    BOOST_TEST(coins() == start);

    BOOST_TEST((bid(bob, lot, 3, 1600).reply.result == EconomyResult::invalid));
    BOOST_TEST((bid(maria, lot, 3, 1700).reply.result == EconomyResult::invalid));
    BOOST_TEST((bid(bob, lot, 3, 5000).reply.result == EconomyResult::invalid));
    BOOST_TEST((buy(maria, lot, 3, 5000).reply.result == EconomyResult::invalid));
    BOOST_TEST((buy(bob, lot, 3, 4999).reply.result == EconomyResult::version_conflict));
    BOOST_TEST((buy(bob, lot, 2, 5000).reply.result == EconomyResult::version_conflict));
    BOOST_TEST(coins() == start);

    auto const bought = buy(bob, lot, 3, 5000);
    BOOST_REQUIRE_MESSAGE((bought.reply.result == EconomyResult::ok), bought.reply.detail);
    kept += 250;
    BOOST_TEST(bought.reply.changes[0].money == 13'800U); // his first offer came back by mail
    BOOST_TEST(mailed_to(sword) == bob);
    BOOST_TEST(by_mail(maria) == 5000 + 100 - 250);
    BOOST_TEST(by_mail(cid) == 1600);
    BOOST_TEST(count("auction") == 0);
    BOOST_TEST(db->scalar_int64("SELECT count(*) FROM item_holder WHERE holder_kind = 3").value().value_or(-1) == 0);
    BOOST_TEST(coins() == start);
    BOOST_TEST((who_is_told(bought.told) == Kinds{{bob, NoticeKind::auction_won}, {bob, NoticeKind::new_mail}, {maria, NoticeKind::auction_sold},
        {maria, NoticeKind::new_mail}, {cid, NoticeKind::auction_outbid}, {cid, NoticeKind::new_mail}}));
    BOOST_TEST(subjects(bob).contains(std::format("auction:won:{}:25:1:5000:5000:100:250", lot)));
    BOOST_TEST(subjects(maria).contains(std::format("auction:sold:{}:25:1:5000:5000:100:250", lot)));
    BOOST_TEST(subjects(cid).contains(std::format("auction:outbid:{}:25:1:5000:5000:100:0", lot)));
    BOOST_TEST((buy(cid, lot, 3, 5000).reply.result == EconomyResult::version_conflict)); // gone
    BOOST_TEST(money(cid) == 18'400);

    // What came by mail is taken as any other, and does not go back.
    auto const box = mailbox(*db, here, {bob, epochs[bob], 50}, at).value();
    auto const won = std::ranges::find_if(box.mails, [](msg::MailEntry const& one) { return one.subject.starts_with("auction:won"); });
    BOOST_REQUIRE((won != box.mails.end()));
    BOOST_TEST((won->sender_kind == msg::MailSenderKind::auction_house));
    BOOST_TEST(won->stationery == 62);
    auto const taken_out = db->transaction([&] {
        return mail(*db, here, msg::MailTakeItem{.receiver = party(bob), .mail = won->mail, .item = {from_db(sword), {msg::OwnerKind::mail, won->mail, 0, 0}, 1},
            .to = {msg::OwnerKind::character, bob, 0, 40}, .cod = 0, .expire_in = month}, at);
    });
    BOOST_REQUIRE_MESSAGE((taken_out->reply.result == EconomyResult::ok), taken_out->reply.detail);
    BOOST_TEST((place(sword) == at_own(bob, 40)));
}

// He buys what he offered the most for: he pays what is missing.
BOOST_AUTO_TEST_CASE(bought_out_by_the_highest_bidder)
{
    auto const start = coins();
    auto const lot = posted(posting(sword, 30, 1000, 5000));
    BOOST_REQUIRE((bid(bob, lot, 0, 2000).reply.result == EconomyResult::ok));
    auto const bought = buy(bob, lot, 1, 5000);
    BOOST_REQUIRE_MESSAGE((bought.reply.result == EconomyResult::ok), bought.reply.detail);
    kept += 250;
    BOOST_TEST(bought.reply.changes[0].money == 15'000U);
    BOOST_TEST(by_mail(bob) == 0);
    BOOST_TEST(by_mail(maria) == 4850);
    BOOST_TEST(coins() == start);
}

BOOST_AUTO_TEST_CASE(asked_again_and_cancelled)
{
    auto const start = coins();
    auto const lot = posted(posting(sword, 30, 1000, 0));
    BOOST_REQUIRE((bid(bob, lot, 0, 1200).reply.result == EconomyResult::ok));
    auto const request = bidding(cid, lot, 1, 1500);
    BOOST_REQUIRE((ask(request, there).reply.result == EconomyResult::ok));
    BOOST_TEST((ask(request, there).reply.result == EconomyResult::stale_epoch)); // its number is taken: nothing is done
    BOOST_TEST(by_mail(bob) == 1200);                                            // once
    BOOST_TEST(money(cid) == 18'500);
    BOOST_TEST((buy(bob, lot, 2, 1600).reply.result == EconomyResult::version_conflict)); // it is not sold so

    BOOST_TEST((cancel(bob, lot, 2).reply.result == EconomyResult::invalid));
    BOOST_TEST((cancel(maria, lot, 1).reply.result == EconomyResult::version_conflict)); // the cut is of another offer
    auto const cancelled = cancel(maria, lot, 2);
    BOOST_REQUIRE_MESSAGE((cancelled.reply.result == EconomyResult::ok), cancelled.reply.detail);
    kept += 100 + 75;
    BOOST_TEST(cancelled.reply.changes[0].money == 9'825U);
    BOOST_TEST(by_mail(cid) == 1500);
    BOOST_TEST(mailed_to(sword) == maria);
    BOOST_TEST(count("auction") == 0);
    BOOST_TEST(coins() == start);
    BOOST_TEST((who_is_told(cancelled.told) == Kinds{{maria, NoticeKind::new_mail}, {cid, NoticeKind::new_mail}}));
    BOOST_TEST((cancel(maria, lot, 2).reply.result == EconomyResult::version_conflict));
    BOOST_TEST(count("item") == 2);

    // Without an offer: the deposit is all she loses.
    auto const other = posted(posting(shield, 31, 1000, 0));
    BOOST_REQUIRE((cancel(maria, other, 0).reply.result == EconomyResult::ok));
    kept += 100;
    BOOST_TEST(money(maria) == 9'725);
    BOOST_TEST(coins() == start);
}

// Who sells has not enough for the cut: nothing changes, the auction goes on.
BOOST_AUTO_TEST_CASE(a_cancel_that_cannot_be_paid)
{
    auto const lot = posted(posting(sword, 30, 1000, 0));
    BOOST_REQUIRE((bid(bob, lot, 0, 20'000).reply.result == EconomyResult::ok)); // all he has
    BOOST_REQUIRE(db->exec("UPDATE character_progress SET money = 999 WHERE character_id = ?", maria).has_value());
    auto const start = coins();
    BOOST_TEST((cancel(maria, lot, 1).reply.result == EconomyResult::not_enough_money));
    BOOST_TEST((bid(cid, lot, 1, 20'001).reply.result == EconomyResult::not_enough_money));
    BOOST_TEST(count("mail") == 0);
    BOOST_TEST(count("auction") == 1);
    BOOST_TEST((place(sword)->holder.kind == HolderKind::auction));
    BOOST_TEST(money(cid) == 20'000);
    BOOST_TEST(coins() == start);
}

BOOST_AUTO_TEST_CASE(over_by_the_clock_across_a_restart)
{
    auto const start = coins();
    auto const unsold = posted(posting(sword, 30, 1000, 0, hour));
    auto const sold = posted(posting(shield, 31, 1000, 0, 2 * hour, hour));
    BOOST_REQUIRE((bid(bob, sold, 0, 2000).reply.result == EconomyResult::ok));
    auto const hers = list<msg::AuctionListOwner>(maria);
    BOOST_REQUIRE(hers.auctions.size() == 2U);
    BOOST_TEST(hers.auctions[0].auction == unsold);
    BOOST_TEST(hers.auctions[0].time_left == hour);
    BOOST_TEST(hers.auctions[0].item.item.at(0).item_id == sword);
    auto const his = list<msg::AuctionListBidder>(bob);
    BOOST_REQUIRE(his.auctions.size() == 1U);
    BOOST_TEST(his.auctions[0].bid == 2000U);
    BOOST_TEST(his.auctions[0].bidder == bob);
    BOOST_TEST(his.auctions[0].version == 1U);
    BOOST_TEST(his.auctions[0].item.item.at(0).stack_count == 5);
    BOOST_TEST(list<msg::AuctionListBidder>(cid).auctions.empty());

    open();
    BOOST_TEST(!some_auctions_are_over(*db, 3, at).value());
    BOOST_TEST(end().unsold == 0U);
    at += hour;
    BOOST_TEST(some_auctions_are_over(*db, 3, at).value());
    BOOST_TEST(!some_auctions_are_over(*db, 2, at).value());
    // Over, and nobody looked yet: it is not for sale, nor can she take it back.
    BOOST_TEST((bid(bob, unsold, 0, 1000).reply.result == EconomyResult::version_conflict));
    BOOST_TEST((cancel(maria, unsold, 0).reply.result == EconomyResult::version_conflict));
    auto const first_end = end();
    kept += 100;
    BOOST_TEST(first_end.unsold == 1U);
    BOOST_TEST(first_end.sold == 0U);
    BOOST_TEST((who_is_told(first_end.told) == Kinds{{maria, NoticeKind::auction_expired}, {maria, NoticeKind::new_mail}}));
    BOOST_TEST(mailed_to(sword) == maria);
    BOOST_TEST(coins() == start);
    at += hour;
    auto const second_end = end();
    kept += 100;
    BOOST_TEST(second_end.sold == 1U);
    BOOST_TEST(mailed_to(shield) == bob);
    BOOST_TEST((who_is_told(second_end.told) == Kinds{{bob, NoticeKind::auction_won}, {bob, NoticeKind::new_mail}, {maria, NoticeKind::auction_sold},
        {maria, NoticeKind::new_mail}}));
    // Her money is on its way.
    BOOST_TEST(second_end.told.back().arrives_at == at + hour);
    BOOST_TEST(db->scalar_int64("SELECT count(*) FROM mail WHERE receiver_id = ? AND money = ? AND deliver_at = ? AND expire_at = ?", maria, 2000 + 100 - 100,
        at + hour, at + hour + month).value().value_or(0) == 1);
    BOOST_TEST(count("auction") == 0);
    BOOST_TEST(coins() == start);
    BOOST_TEST(end().told.empty());
}

BOOST_AUTO_TEST_CASE(many_are_over_a_few_at_a_time)
{
    std::vector<gen::ItemRow> rings;
    for (int i = 0; i < 5; ++i)
        rings.push_back(item(first + 10 + i, static_cast<std::int16_t>(40 + i)));
    applied(of_maria(seqs[maria]++, rings, 10'000));
    for (int i = 0; i < 5; ++i)
        posted(posting(first + 10 + i, static_cast<std::uint16_t>(40 + i), 10, 0, hour + static_cast<std::uint32_t>(i)));
    auto const start = coins();
    at += 2 * hour;
    BOOST_TEST(end(2).more);
    BOOST_TEST(count("auction") == 3);
    BOOST_TEST(end(2).more);
    auto const last = end(2);
    BOOST_TEST(!last.more);
    BOOST_TEST(last.unsold == 1U);
    kept += 500;
    BOOST_TEST(coins() == start);
    for (int i = 0; i < 5; ++i)
        BOOST_TEST(mailed_to(first + 10 + i) == maria);
}

// Two whose item is gone, one of them with an offer: they stay as they are, are named, and hold up nobody.
BOOST_AUTO_TEST_CASE(damaged_ones_hold_up_nobody)
{
    std::vector<gen::ItemRow> rings;
    for (int i = 0; i < 5; ++i)
        rings.push_back(item(first + 10 + i, static_cast<std::int16_t>(40 + i)));
    applied(of_maria(seqs[maria]++, rings, 10'000));
    std::vector<std::int64_t> all;
    for (int i = 0; i < 5; ++i) // all over at the same time: their number decides
        all.push_back(to_db(posted(posting(first + 10 + i, static_cast<std::uint16_t>(40 + i), 10, 0))));
    BOOST_REQUIRE((bid(bob, from_db(all[1]), 0, 1200).reply.result == EconomyResult::ok));
    BOOST_REQUIRE((bid(cid, from_db(all[3]), 0, 1300).reply.result == EconomyResult::ok));
    BOOST_REQUIRE(db->exec("DELETE FROM item WHERE holder_kind = 3 AND holder_id IN (?, ?)", all[0], all[1]).value() == 2);
    auto const start = coins();
    at += hour;
    auto const one = end(2);
    BOOST_TEST(one.more);
    BOOST_TEST(one.sold + one.unsold == 0U);
    BOOST_TEST(one.told.empty());
    BOOST_REQUIRE(one.damaged.size() == 2U);
    BOOST_TEST(one.damaged[0].id == all[0]);
    BOOST_TEST(one.damaged[0].why == std::format("auction {} has no item", all[0]));
    BOOST_TEST(one.damaged[1].id == all[1]);
    auto const two = end(2, one.last);
    BOOST_TEST(two.more);
    BOOST_TEST(two.sold == 1U);
    BOOST_TEST(two.unsold == 1U);
    BOOST_TEST(two.damaged.empty());
    auto const three = end(2, two.last);
    BOOST_TEST(!three.more);
    BOOST_TEST(three.unsold == 1U);
    BOOST_TEST(end(2, three.last).damaged.empty());
    kept += 100 + 100 + 65;
    BOOST_TEST(mailed_to(first + 12) == maria);
    BOOST_TEST(mailed_to(first + 13) == cid);
    BOOST_TEST(mailed_to(first + 14) == maria);
    // Nothing of the damaged ones is lost, the offer neither.
    BOOST_TEST(count("auction") == 2);
    BOOST_TEST(by_mail(bob) == 0);
    BOOST_TEST(db->scalar_int64("SELECT current_bid FROM auction WHERE auction_id = ?", all[1]).value().value_or(0) == 1200);
    BOOST_TEST(coins() == start);
}

// It fails when a part of it is already written: the letters go with it.
BOOST_AUTO_TEST_CASE(a_damaged_one_leaves_nothing_half_done)
{
    auto const lot = posted(posting(sword, 30, 1000, 0));
    auto const other = posted(posting(shield, 31, 1000, 0));
    BOOST_REQUIRE((bid(bob, lot, 0, 1200).reply.result == EconomyResult::ok));
    // Two items in one auction: the second keeps it from being removed, once all the letters are written.
    BOOST_REQUIRE(db->exec("UPDATE item SET holder_id = ?, slot = 1 WHERE item_id = ?", to_db(lot), shield).value() == 1);
    BOOST_REQUIRE(db->exec("DELETE FROM auction WHERE auction_id = ?", to_db(other)).value() == 1);
    at += hour;
    auto const done = end();
    BOOST_REQUIRE(done.damaged.size() == 1U);
    BOOST_TEST(done.told.empty());
    BOOST_TEST(count("mail") == 0);
    BOOST_TEST(count("auction") == 1);
    BOOST_TEST((place(sword)->holder == Holder{HolderKind::auction, to_db(lot), 3}));
    // Repaired by hand, it ends.
    BOOST_REQUIRE(db->exec("DELETE FROM item WHERE item_id = ?", shield).value() == 1);
    BOOST_TEST(end().sold == 1U);
    BOOST_TEST(mailed_to(sword) == bob);
}

// Two maps on the same version: one wins, the other pays nothing.
BOOST_AUTO_TEST_CASE(two_maps_bid_at_once)
{
    auto const lot = posted(posting(sword, 30, 1000, 0));
    auto const start = coins();
    auto const from_b = bidding(bob, lot, 0, 1300);
    auto const from_c = bidding(cid, lot, 0, 1400);
    BOOST_TEST((ask(from_c, there).reply.result == EconomyResult::ok));
    BOOST_TEST((ask(from_b).reply.result == EconomyResult::version_conflict));
    BOOST_TEST(money(bob) == 20'000);
    BOOST_TEST(money(cid) == 18'600);
    BOOST_TEST(coins() == start);
}

BOOST_AUTO_TEST_CASE(what_cannot_be_posted)
{
    auto const refused = [&](msg::AuctionPost const& wanted, EconomyResult why) {
        auto const before = coins();
        auto const answer = ask(wanted).reply;
        BOOST_TEST((answer.result == why), static_cast<int>(answer.result) << ": " << answer.detail);
        BOOST_TEST(coins() == before);
        BOOST_TEST(count("auction") == 0);
        BOOST_TEST(lease(maria).last_seq == wanted.seller.seq); // its number is taken, refused or not
    };
    refused(posting(sword, 33, 1000, 0), EconomyResult::item_not_found); // the map is wrong about the slot
    refused(posting(sword, 30, 2000, 1000), EconomyResult::invalid);
    auto wrong = posting(shield, 31, 1000, 0);
    wrong.item.count = 4;
    refused(wrong, EconomyResult::item_not_found);
    applied(of_bob(seqs[bob]++, {item(first + 30, 30, 25)}, 20'000));
    wrong = posting(first + 30, 30, 1000, 0);
    wrong.item.location.owner = bob; // what another has, wherever it is
    refused(wrong, EconomyResult::invalid);
    wrong = posting(sword, 30, 1000, 0);
    wrong.deposit = 10'001;
    refused(wrong, EconomyResult::not_enough_money);
    refused(posting(sword, 30, 1, msg::max_money), EconomyResult::too_much_money); // with the deposit, no purse can take it
    BOOST_TEST((place(sword) == at_own(maria, 30)));
    // A bag with something in it stays where it is.
    applied(of_maria(seqs[maria]++, {item(first + 20, 19, 50), item(first + 21, 0, 25, 1, first + 20)}, 10'000));
    refused(posting(first + 20, 19, 1000, 0), EconomyResult::invalid);
    // Who does not hold her asks nothing for her.
    BOOST_TEST((ask(posting(sword, 30, 1000, 0), there).reply.result == EconomyResult::not_holder));
    BOOST_TEST((auctions_of(*db, there, msg::AuctionListOwner{maria, m}, at)->result == msg::AuctionListResult::not_holder));
    BOOST_TEST((auctions_of(*db, here, msg::AuctionListOwner{maria, m - 1}, at)->result == msg::AuctionListResult::stale_epoch));
    BOOST_TEST((auctions_of(*db, here, msg::AuctionListOwner{0x7000, 1}, at)->result == msg::AuctionListResult::not_found));
}

BOOST_AUTO_TEST_CASE(each_house_has_its_own)
{
    auto wanted_there = posting(sword, 30, 1000, 5000);
    wanted_there.house = msg::AuctionHouse::horde;
    auto const lot = posted(wanted_there);
    BOOST_TEST((bid(bob, lot, 0, 1000).reply.result == EconomyResult::version_conflict));
    BOOST_TEST((buy(bob, lot, 0, 5000).reply.result == EconomyResult::version_conflict));
    auto there_too = bidding(bob, lot, 0, 1000);
    there_too.house = msg::AuctionHouse::horde;
    BOOST_TEST((ask(there_too).reply.result == EconomyResult::ok));
    BOOST_TEST((list<msg::AuctionListOwner>(maria).auctions.at(0).house == msg::AuctionHouse::horde));
    BOOST_TEST((cancel(maria, lot, 1).reply.result == EconomyResult::ok));
    BOOST_TEST(db->scalar_int64("SELECT count(*) FROM mail WHERE sender_entry = 1").value().value_or(0) == 2);
}

// Deleted while it is for sale: what comes back waits for them, and is there when they are given back.
BOOST_AUTO_TEST_CASE(whoever_is_deleted_loses_nothing)
{
    auto const start = coins();
    auto const lot = posted(posting(sword, 30, 1000, 0));
    BOOST_REQUIRE((bid(bob, lot, 0, 1200).reply.result == EconomyResult::ok));
    BOOST_REQUIRE(db->exec("UPDATE character_lease SET process_id = NULL").has_value()); // they left the world
    BOOST_REQUIRE(delete_character(*db, news, 3, maria, now).has_value());
    BOOST_REQUIRE(delete_character(*db, news, 3, bob, now).has_value());
    at += hour;
    BOOST_TEST(end().sold == 1U);
    kept += 60;
    BOOST_TEST(mailed_to(sword) == bob);
    BOOST_TEST(by_mail(maria) == 1200 + 100 - 60);
    BOOST_TEST(coins() == start);
    BOOST_REQUIRE(restore_character(*db, 3, bob, rules).has_value());
    BOOST_TEST(mail_summary(*db, bob, at)->unread == 1U);
}

BOOST_AUTO_TEST_SUITE_END()
