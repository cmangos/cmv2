// SPDX-License-Identifier: MIT
#include "vault/db/Auctions.h"

#include "vault/db/Ids.h"
#include "vault/db/Mail.h"

#include <cm/store/Units.h>

#include <algorithm>
#include <format>
#include <iterator>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace cm::vault
{

namespace msg = link::msg;
using msg::EconomyResult;
using msg::NoticeKind;
using store::Error;
using Outcome = cm::expected<Effects, Refused>;

namespace
{

cm::unexpected<Refused> broken(Error error)
{
    return cm::unexpected(Refused{.error = std::move(error), .result = {}, .why = {}});
}

cm::unexpected<Refused> refuse(EconomyResult result, std::string why)
{
    return cm::unexpected(Refused{.error = {}, .result = result, .why = std::move(why)});
}

struct Lot
{
    std::int64_t id = 0;
    std::int64_t realm = 0;
    msg::AuctionHouse house = msg::AuctionHouse::alliance;
    std::int64_t seller = 0;
    std::int64_t start_bid = 0;
    std::int64_t buyout = 0; // 0: none
    std::int64_t bid = 0;    // 0: none yet
    std::int64_t bidder = 0; // 0: nobody
    std::int64_t deposit = 0;
    std::int64_t cut_permille = 0;
    std::int64_t expire_at = 0;
    std::int64_t money_delay = 0;
    std::int64_t mail_stays = 0;
    std::int64_t version = 0;

    [[nodiscard]] Holder holder() const { return {HolderKind::auction, id, realm}; }
    [[nodiscard]] std::int64_t cut_of(std::int64_t price) const { return price * cut_permille / 1000; }
};

template <class... Args>
cm::expected<std::vector<Lot>, Error> lots(store::Database& db, std::string_view where, Args const&... args)
{
    std::vector<Lot> out;
    auto const read = store::each_row(
        db.query(std::format("SELECT auction_id, realm_id, house, seller_id, start_bid, buyout, current_bid, bidder_id, deposit, cut_permille, expire_at, "
                             "money_delay, mail_stays, row_version FROM auction WHERE {}",
                     where),
            args...),
        [&](store::Statement const& row) {
            out.push_back({row.int64(0), row.int64(1), static_cast<msg::AuctionHouse>(row.int64(2)), row.int64(3), row.int64(4), row.int64(5), row.int64(6),
                row.optional_int64(7).value_or(0), row.int64(8), row.int64(9), row.int64(10), row.int64(11), row.int64(12), row.int64(13)});
        });
    if (!read)
        return cm::unexpected(read.error());
    return out;
}

// What is sold.
struct Goods
{
    std::int64_t item = 0;
    std::int64_t entry = 0;
    std::int64_t count = 0;
};

// The letters of an auction, and who is told of what.
class Letters
{
public:
    Letters(store::Database& db, Lot const& lot, Goods const& goods, std::int64_t now) : m_db(db), m_lot(lot), m_goods(goods), m_now(now) {}

    // Its number. `amount`: what was offered or paid; `cut`: what the house keeps.
    [[nodiscard]] cm::expected<std::int64_t, Refused> write(
        std::int64_t to, std::string_view what, std::int64_t money, std::int64_t amount, std::int64_t cut, std::int64_t delay = 0)
    {
        HouseLetter letter{.realm = m_lot.realm, .receiver = to, .house = m_lot.house, .subject = {}, .money = money, .deliver_at = m_now + delay,
            .expire_at = m_now + delay + m_lot.mail_stays};
        letter.subject = std::format("auction:{}:{}:{}:{}:{}:{}:{}:{}", what, m_lot.id, m_goods.entry, m_goods.count, amount, m_lot.buyout, m_lot.deposit, cut);
        auto const id = put_letter(m_db, letter);
        if (!id)
            return id;
        mails.push_back(*id);
        told.push_back({static_cast<std::uint32_t>(to), *id, 0, letter.deliver_at});
        return id;
    }
    void tell(std::int64_t who, NoticeKind what, std::int64_t about, std::int64_t amount)
    {
        told.push_back({static_cast<std::uint32_t>(who), m_lot.id, static_cast<std::uint32_t>(about), m_now, what, static_cast<std::uint32_t>(amount),
            static_cast<std::int32_t>(m_goods.entry)});
    }
    // Who offered the most until now gets it back: by another's offer, or because nothing is sold any more.
    [[nodiscard]] cm::expected<void, Refused> give_the_offer_back(std::string_view why, std::int64_t amount)
    {
        return write(m_lot.bidder, why, m_lot.bid, amount, 0).transform([](std::int64_t) {});
    }
    [[nodiscard]] cm::expected<void, Refused> put_the_item_in(std::int64_t mail)
    {
        if (auto const moved = move_item(m_db, m_goods.item, {{HolderKind::mail, mail, m_lot.realm}, 0, 0}); !moved)
            return broken(moved.error());
        return {};
    }

    std::vector<std::int64_t> mails;
    std::vector<Told> told;

private:
    store::Database& m_db;
    Lot const& m_lot;
    Goods const& m_goods;
    std::int64_t m_now;
};

cm::expected<std::optional<Goods>, Error> find_goods(store::Database& db, Lot const& lot)
{
    std::optional<Goods> out;
    auto const read = store::each_row(
        db.query("SELECT item_id, entry, stack_count FROM item WHERE holder_kind = ? AND holder_id = ?", HolderKind::auction, lot.id),
        [&](store::Statement const& row) { out = Goods{row.int64(0), row.int64(1), row.int64(2)}; });
    if (!read)
        return cm::unexpected(read.error());
    return out;
}

cm::expected<Goods, Refused> goods_of(store::Database& db, Lot const& lot)
{
    auto const found = find_goods(db, lot);
    if (!found)
        return broken(found.error());
    if (auto const& goods = *found)
        return *goods;
    return broken({store::ErrorKind::constraint, 0, std::format("auction {} has no item", lot.id)});
}

// Once it holds nothing.
cm::expected<void, Refused> remove(store::Database& db, Lot const& lot)
{
    if (auto const gone = db.exec("DELETE FROM auction WHERE auction_id = ?", lot.id); !gone)
        return broken(gone.error());
    if (auto const gone = remove_holder(db, lot.holder()); !gone)
        return broken(gone.error());
    return {};
}

// To `buyer` for `price`, which is not in the auction (a buyout), or is (the highest offer, when it is over).
cm::expected<void, Refused> sell(store::Database& db, Lot const& lot, std::int64_t buyer, std::int64_t price, Letters& letters)
{
    auto const cut = lot.cut_of(price);
    letters.tell(buyer, NoticeKind::auction_won, lot.seller, price);
    auto const won = letters.write(buyer, "won", 0, price, cut);
    if (!won)
        return cm::unexpected(won.error());
    if (auto const put = letters.put_the_item_in(*won); !put)
        return put;
    letters.tell(lot.seller, NoticeKind::auction_sold, buyer, price);
    if (auto const sold = letters.write(lot.seller, "sold", price + lot.deposit - cut, price, cut, lot.money_delay); !sold)
        return cm::unexpected(sold.error());
    return remove(db, lot);
}

// By the clock: to who offered the most, or back to who sells it.
cm::expected<void, Refused> end(store::Database& db, Lot const& lot, std::int64_t now, std::vector<Told>& told)
{
    auto const goods = goods_of(db, lot);
    if (!goods)
        return cm::unexpected(goods.error());
    Letters letters{db, lot, *goods, now};
    cm::expected<void, Refused> done;
    if (lot.bidder != 0)
        done = sell(db, lot, lot.bidder, lot.bid, letters);
    else
    {
        letters.tell(lot.seller, NoticeKind::auction_expired, 0, 0);
        done = letters.write(lot.seller, "expired", 0, 0, 0)
                   .and_then([&](std::int64_t mail) { return letters.put_the_item_in(mail); })
                   .and_then([&] { return remove(db, lot); });
    }
    if (done)
        told = std::move(letters.told);
    return done;
}

// Without an error of the database it is no fault of this auction: no number is left for a letter.
Error error_of(Refused const& refused)
{
    return refused.error.value_or(Error{store::ErrorKind::sql, 0, refused.why});
}

// Its seller is erased: what is sold goes with him, the offer goes back to who made it.
cm::expected<void, Refused> withdraw(store::Database& db, Lot const& lot, Goods const& goods, std::int64_t now, std::vector<Told>& told)
{
    Letters letters{db, lot, goods, now};
    if (lot.bidder != 0)
        if (auto const returned = letters.give_the_offer_back("cancelled", lot.bid); !returned)
            return returned;
    if (auto const gone = destroy_items(db, lot.holder()); !gone)
        return broken(gone.error());
    if (auto const gone = remove(db, lot); !gone)
        return gone;
    told = std::move(letters.told);
    return {};
}

// As the map shows it, and not over.
cm::expected<Lot, Refused> as_shown(store::Database& db, Acting const& by, std::uint64_t auction, std::uint32_t version)
{
    auto found = lots(db, "auction_id = ? AND realm_id = ?", to_db(auction), by.map.realm);
    if (!found)
        return broken(found.error());
    if (found->empty() || found->front().expire_at <= by.now)
        return refuse(EconomyResult::version_conflict, std::format("auction {} is over", auction));
    if (found->front().version != std::int64_t{version})
        return refuse(EconomyResult::version_conflict, std::format("auction {} is at version {}, not {}", auction, found->front().version, version));
    return found->front();
}

Outcome post(store::Database& db, Acting const& by, msg::AuctionPost const& wanted)
{
    if (wanted.item.location.kind != msg::OwnerKind::character || wanted.item.location.owner != by.character)
        return refuse(EconomyResult::invalid, std::format("item {} is not the seller's", wanted.item.item));
    if (wanted.buyout != 0 && wanted.buyout < wanted.start_bid)
        return refuse(EconomyResult::invalid, "a buyout below the first offer");
    // All of it goes in one letter, and into one purse, in the end.
    if (std::int64_t{std::max(wanted.buyout, wanted.start_bid)} + wanted.deposit > std::int64_t{msg::max_money})
        return refuse(EconomyResult::too_much_money, "more than anybody can have");
    auto const taken = take_ids(db, IdKind::auction);
    if (!taken)
        return broken(taken.error());
    auto const& id = *taken;
    if (!id)
        return refuse(EconomyResult::limit_reached, "no number is left for an auction");
    Lot lot;
    lot.id = *id;
    lot.realm = by.map.realm;
    if (auto const holder = add_holder(db, lot.holder()); !holder)
        return broken(holder.error());
    auto const written = db.exec("INSERT INTO auction (auction_id, realm_id, house, seller_id, start_bid, buyout, deposit, cut_permille, expire_at, money_delay, "
                                 "mail_stays) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
        lot.id, lot.realm, wanted.house, by.character, wanted.start_bid, wanted.buyout, wanted.deposit, wanted.cut_permille, by.now + wanted.duration,
        wanted.money_delay, wanted.mail_expire_in);
    if (!written)
        return broken(written.error());
    Effects out;
    out.money = -std::int64_t{wanted.deposit};
    out.auctions = {lot.id};
    out.moves.push_back({to_db(wanted.item.item), {lot.holder(), 0, 0}});
    out.record = lot.id;
    return out;
}

Outcome bid(store::Database& db, Acting const& by, msg::AuctionBid const& wanted)
{
    auto const lot = as_shown(db, by, wanted.auction, wanted.version);
    if (!lot)
        return cm::unexpected(lot.error());
    if (lot->house != wanted.house)
        return refuse(EconomyResult::version_conflict, std::format("auction {} is in another house", lot->id));
    if (lot->seller == by.character)
        return refuse(EconomyResult::invalid, "an offer for one's own auction");
    std::int64_t const amount = wanted.amount;
    if (amount < lot->start_bid || amount <= lot->bid)
        return refuse(EconomyResult::invalid, std::format("an offer of {}, after {} and from {} on", amount, lot->bid, lot->start_bid));
    if (lot->buyout != 0 && amount >= lot->buyout)
        return refuse(EconomyResult::invalid, "at this price it is bought out");
    if (amount + lot->deposit > std::int64_t{msg::max_money})
        return refuse(EconomyResult::too_much_money, "more than anybody can have");
    auto const goods = goods_of(db, *lot);
    if (!goods)
        return cm::unexpected(goods.error());
    Letters letters{db, *lot, *goods, by.now};
    bool const raises = lot->bidder == by.character;
    if (!raises && lot->bidder != 0)
    {
        letters.tell(lot->bidder, NoticeKind::auction_outbid, by.character, amount);
        if (auto const back = letters.give_the_offer_back("outbid", amount); !back)
            return cm::unexpected(back.error());
    }
    if (auto const written = db.exec("UPDATE auction SET current_bid = ?, bidder_id = ?, row_version = row_version + 1 WHERE auction_id = ?", amount,
            by.character, lot->id);
        !written)
        return broken(written.error());
    Effects out;
    out.money = raises ? lot->bid - amount : -amount;
    out.mails = std::move(letters.mails);
    out.told = std::move(letters.told);
    out.record = lot->id;
    return out;
}

Outcome buy(store::Database& db, Acting const& by, msg::AuctionBuyout const& wanted)
{
    auto const lot = as_shown(db, by, wanted.auction, wanted.version);
    if (!lot)
        return cm::unexpected(lot.error());
    if (lot->house != wanted.house || lot->buyout == 0 || lot->buyout != std::int64_t{wanted.price})
        return refuse(EconomyResult::version_conflict, std::format("auction {} is not sold for {} here", lot->id, wanted.price));
    if (lot->seller == by.character)
        return refuse(EconomyResult::invalid, "one's own auction");
    auto const goods = goods_of(db, *lot);
    if (!goods)
        return cm::unexpected(goods.error());
    Letters letters{db, *lot, *goods, by.now};
    bool const raises = lot->bidder == by.character;
    if (!raises && lot->bidder != 0)
    {
        letters.tell(lot->bidder, NoticeKind::auction_outbid, by.character, lot->buyout);
        if (auto const back = letters.give_the_offer_back("outbid", lot->buyout); !back)
            return cm::unexpected(back.error());
    }
    if (auto const sold = sell(db, *lot, by.character, lot->buyout, letters); !sold)
        return cm::unexpected(sold.error());
    Effects out;
    out.money = raises ? lot->bid - lot->buyout : -lot->buyout;
    out.price = lot->cut_of(lot->buyout);
    out.mails = std::move(letters.mails);
    out.told = std::move(letters.told);
    out.record = lot->id;
    return out;
}

Outcome cancel(store::Database& db, Acting const& by, msg::AuctionCancel const& wanted)
{
    auto const lot = as_shown(db, by, wanted.auction, wanted.version);
    if (!lot)
        return cm::unexpected(lot.error());
    if (lot->seller != by.character)
        return refuse(EconomyResult::invalid, std::format("auction {} is another's", lot->id));
    auto const goods = goods_of(db, *lot);
    if (!goods)
        return cm::unexpected(goods.error());
    auto const cut = lot->cut_of(lot->bid); // nothing without an offer
    Letters letters{db, *lot, *goods, by.now};
    auto const back = letters.write(lot->seller, "cancelled", 0, 0, cut);
    if (!back)
        return cm::unexpected(back.error());
    if (auto const put = letters.put_the_item_in(*back); !put)
        return cm::unexpected(put.error());
    if (lot->bidder != 0)
        if (auto const returned = letters.give_the_offer_back("cancelled", lot->bid); !returned)
            return cm::unexpected(returned.error());
    if (auto const gone = remove(db, *lot); !gone)
        return cm::unexpected(gone.error());
    Effects out;
    out.money = -cut;
    out.price = lot->deposit + cut;
    out.mails = std::move(letters.mails);
    out.told = std::move(letters.told);
    out.record = lot->id;
    return out;
}

template <class T>
cm::expected<Acted, Error> about(store::Database& db, MapOf const& map, msg::EconomyParty const& by, T const& wanted, std::int64_t now,
    Outcome (*work)(store::Database&, Acting const&, T const&))
{
    Action action;
    action.by = by;
    action.auction = to_db(wanted.auction);
    action.work = [&wanted, work](store::Database& on, Acting const& acting) { return work(on, acting, wanted); };
    return act(db, map, action, now);
}

cm::expected<msg::AuctionListReply, Error> list(
    store::Database& db, MapOf const& map, std::uint32_t character, Epoch epoch, std::string_view where, std::int64_t now)
{
    msg::AuctionListReply out;
    auto const may = may_read(db, map, character, epoch);
    if (!may)
        return cm::unexpected(may.error());
    switch (*may)
    {
    case Reads::yes: break;
    case Reads::not_found: out.result = msg::AuctionListResult::not_found; return out;
    case Reads::not_holder: out.result = msg::AuctionListResult::not_holder; return out;
    case Reads::stale_epoch: out.result = msg::AuctionListResult::stale_epoch; return out;
    }
    auto const found = lots(db, where, character, std::int64_t{msg::max_auction_list});
    if (!found)
        return cm::unexpected(found.error());
    for (auto const& lot : *found)
    {
        auto item = read_items(db, lot.holder());
        if (!item)
            return cm::unexpected(item.error());
        auto const money = [](std::int64_t value) { return static_cast<std::uint32_t>(value); };
        out.auctions.push_back({.auction = from_db(lot.id), .house = lot.house, .seller = static_cast<std::uint32_t>(lot.seller), .start_bid = money(lot.start_bid),
            .buyout = money(lot.buyout), .bid = money(lot.bid), .bidder = static_cast<std::uint32_t>(lot.bidder), .deposit = money(lot.deposit),
            .cut_permille = static_cast<std::uint16_t>(lot.cut_permille),
            .time_left = static_cast<std::uint32_t>(std::clamp<std::int64_t>(lot.expire_at - now, 0, std::numeric_limits<std::uint32_t>::max())),
            .version = static_cast<std::uint32_t>(lot.version), .item = std::move(*item)});
    }
    return out;
}

} // namespace

cm::expected<Acted, Error> auction(store::Database& db, MapOf const& map, msg::AuctionPost const& wanted, std::int64_t now)
{
    Action action;
    action.by = wanted.seller;
    action.items = {wanted.item};
    action.work = [&wanted](store::Database& on, Acting const& by) { return post(on, by, wanted); };
    return act(db, map, action, now);
}

cm::expected<Acted, Error> auction(store::Database& db, MapOf const& map, msg::AuctionBid const& wanted, std::int64_t now)
{
    return about(db, map, wanted.bidder, wanted, now, &bid);
}

cm::expected<Acted, Error> auction(store::Database& db, MapOf const& map, msg::AuctionBuyout const& wanted, std::int64_t now)
{
    return about(db, map, wanted.buyer, wanted, now, &buy);
}

cm::expected<Acted, Error> auction(store::Database& db, MapOf const& map, msg::AuctionCancel const& wanted, std::int64_t now)
{
    return about(db, map, wanted.seller, wanted, now, &cancel);
}

cm::expected<msg::AuctionListReply, Error> auctions_of(store::Database& db, MapOf const& map, msg::AuctionListOwner const& wanted, std::int64_t now)
{
    return list(db, map, wanted.character, wanted.epoch, "seller_id = ? ORDER BY auction_id LIMIT ?", now);
}

cm::expected<msg::AuctionListReply, Error> auctions_of(store::Database& db, MapOf const& map, msg::AuctionListBidder const& wanted, std::int64_t now)
{
    return list(db, map, wanted.character, wanted.epoch, "bidder_id = ? ORDER BY auction_id LIMIT ?", now);
}

cm::expected<bool, Error> some_auctions_are_over(store::Database& db, std::int64_t realm, std::int64_t now)
{
    return db.scalar_int64("SELECT 1 FROM auction WHERE realm_id = ? AND expire_at <= ? LIMIT 1", realm, now).transform([](auto const& one) {
        return one.has_value();
    });
}

cm::expected<AuctionsOver, Error> end_auctions(store::Database& db, std::int64_t realm, std::int64_t now, LookedAt const& after, std::int64_t limit)
{
    auto const over = lots(db, "realm_id = ? AND expire_at <= ? AND (expire_at > ? OR (expire_at = ? AND auction_id > ?)) ORDER BY expire_at, auction_id LIMIT ?",
        realm, now, after.expire_at, after.expire_at, after.id, limit);
    if (!over)
        return cm::unexpected(over.error());
    AuctionsOver out;
    out.last = over->empty() ? after : LookedAt{over->back().expire_at, over->back().id};
    out.more = std::ssize(*over) == limit;
    for (auto const& lot : *over)
    {
        std::vector<Told> told;
        auto const wrong = done_or_damaged(db, [&]() -> cm::expected<void, Error> {
            auto done = end(db, lot, now, told);
            if (done)
                return {};
            return cm::unexpected(error_of(done.error())); // no number for one: none can end
        });
        if (!wrong)
            return cm::unexpected(wrong.error());
        if (auto const& why = *wrong)
        {
            out.damaged.push_back({lot.id, *why});
            continue;
        }
        ++(lot.bidder != 0 ? out.sold : out.unsold);
        std::ranges::move(told, std::back_inserter(out.told));
    }
    return out;
}

cm::expected<std::vector<Told>, Error> erase_auctions(store::Database& db, std::int64_t character, std::int64_t now)
{
    std::vector<Told> out;
    auto const its = lots(db, "seller_id = ? OR bidder_id = ? ORDER BY auction_id", character, character);
    if (!its)
        return cm::unexpected(its.error());
    for (auto const& lot : *its)
    {
        auto const goods = find_goods(db, lot);
        if (!goods)
            return cm::unexpected(goods.error());
        std::vector<Told> told;
        cm::expected<void, Refused> done;
        if (lot.bidder != 0 && lot.expire_at <= now && *goods)
            done = end(db, lot, now, told); // won already, though the clock has not looked at it yet
        else if (lot.seller == character)
            done = withdraw(db, lot, goods->value_or(Goods{}), now, told);
        else if (auto const freed =
                     db.exec("UPDATE auction SET current_bid = 0, bidder_id = NULL, row_version = row_version + 1 WHERE auction_id = ?", lot.id);
                 !freed)
            return cm::unexpected(freed.error());
        if (!done)
            return cm::unexpected(error_of(done.error()));
        std::ranges::move(told, std::back_inserter(out));
    }
    return out;
}

} // namespace cm::vault
