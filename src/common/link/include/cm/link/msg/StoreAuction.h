// SPDX-License-Identifier: MIT
// The auction house between a map process and the store:
//   0x1310-0x1315  the auction house's economy actions (map → the store): keyed **and** numbered durable writes on the
//                  frame of msg/StoreEconomy.h (each carries its party, the character whose bags or money it touches,
//                  and gets an EconomyReply after the commit, applied by the map only then), and two reads: the
//                  auctions a character sells, the auctions it leads
//   0x1510-0x1512  the mirror of a house (the store → the maps that host an auctioneer): a snapshot at a version, then
//                  every change after its commit, numbered per house; search runs on the map, which has the player's
//                  state (can they use the item, do they know the recipe)
//
// An auction is a record of the store: its item has the auction for holder, at (0, 0); it holds
// money (its deposit, and the highest bid while it has a bidder) and never disappears while it holds an item or money.
// Each realm has three houses (Alliance, Horde, neutral; one only while the realm's cross_faction rules allow the
// auction house: every house named is then the Alliance's). **No game rule is in the store**: the deposit, the cut, the
// duration, the delay of the seller's money (3.3.5a: an hour) and the mails' expiry are the map's, given at the post
// and kept with the auction; the minimum raise of a bid is the map's too (it checks it against the version it shows:
// the store refuses any bid on another version). What the store does with them:
//   post      the item from the seller's bags into a new auction; the deposit from the seller into the auction
//   bid       the amount from the bidder into the auction; the former bid out of it, into a refund mail to the former
//             bidder (the same transaction, its `auction_outbid` notice too); the same bidder raising its own bid pays
//             the difference
//   buyout    the price from the buyer; the item into a mail to the buyer, the price + deposit − cut into a mail to the
//             seller (on its way for `money_delay`), the cut destroyed; a former bidder refunded by mail
//   cancel    the item back to the seller by mail; the deposit destroyed; with a bidder, the seller pays the cut
//             (destroyed) and the bidder is refunded by mail
//   end       (the store's own task, by its clock, across restarts) no bidder: the item back to the seller by mail, the
//             deposit destroyed (`auction_expired`); a bidder: as a buyout at the bid (`auction_won`, `auction_sold`)
// Refusals (EconomyResult): `version_conflict` the auction is gone, ended, of another house, or not at the version the
// map shows (another bid came first: the map's money never left); `not_enough_money`; `item_not_found`; `invalid` a
// bid on one's own auction, a bid not above the current one or at or above the buyout (a buyout), a cancel of another
// character's auction, a post of an item that is not the seller's.
#pragma once

#include <cm/link/Limits.h>
#include <cm/link/Message.h>
#include <cm/link/Messages.h>
#include <cm/link/msg/StoreData.h>
#include <cm/link/msg/StoreEconomy.h>

#include <cstdint>
#include <string_view>
#include <vector>

namespace cm::link
{

namespace msg
{

inline constexpr std::size_t max_auction_list = 0xFFFF;      // auctions in one list (a character's)
inline constexpr std::size_t max_auction_snapshot = 200000;  // auctions of one house in one snapshot (16 MiB bounds it)
inline constexpr std::uint16_t max_cut_permille = 1000;

// The realm's houses (auction.house_id).
enum class AuctionHouse : std::uint8_t
{
    alliance,
    horde,
    neutral,
};

// An auction as a map shows it: in the mirror, in a character's lists.
struct AuctionView
{
    std::uint64_t auction = 1;
    AuctionHouse house = AuctionHouse::alliance;
    std::uint32_t seller = 0;      // 0: the system
    std::uint32_t start_bid = 0;
    std::uint32_t buyout = 0;      // 0: none
    std::uint32_t bid = 0;         // the highest bid; 0: none yet
    std::uint32_t bidder = 0;      // 0: none
    std::uint32_t deposit = 0;
    std::uint16_t cut_permille = 0;
    std::uint32_t time_left = 0;   // seconds (a duration, never an instant)
    std::uint32_t version = 0;     // the auction's version: a bid, a buyout or a cancel names it
    gen::ItemRows item;            // its item with its children, at (0, 0) in the auction

    static void fields(auto& self, auto& io)
    {
        io.u64(self.auction, 0, 0xFFFFFFFF);
        io.enumeration(self.house, AuctionHouse::neutral);
        io.u32(self.seller, 0, limits::max_character);
        io.u32(self.start_bid, 0, max_money);
        io.u32(self.buyout, 0, max_money);
        io.u32(self.bid, 0, max_money);
        io.u32(self.bidder, 0, limits::max_character);
        io.u32(self.deposit, 0, max_money);
        io.u16(self.cut_permille, 0, max_cut_permille);
        io.u32(self.time_left);
        io.u32(self.version);
        io.object(self.item);
        io.require(self.item.item.size() <= max_economy_items);
    }
    friend bool operator==(AuctionView const&, AuctionView const&) = default;
};

// --- 0x1310-0x1315: the auction house's actions --------------------------------------------------------------------

// map → the store (dwk, in the seller's sequence): a new auction. Reply (EconomyReply): `record` the auction id; the
// seller's change (money − deposit, items_removed).
struct AuctionPost
{
    static constexpr Opcode opcode{0x1310};
    static constexpr MessageClass message_class = MessageClass::durable_keyed;
    using Reply = EconomyReply;

    std::uint64_t key = 0; // idempotency key: non-zero, unique per sender
    EconomyParty seller;
    AuctionHouse house = AuctionHouse::alliance;
    ItemExpected item;             // the seller's, where the map believes, with its whole stack
    std::uint32_t start_bid = 1;
    std::uint32_t buyout = 0;      // 0: none; else at least the start bid (else `invalid`)
    std::uint32_t duration = 0;    // seconds (the game's: 2, 8, 24 or 48 hours, or 12, 24, 48)
    std::uint32_t deposit = 0;     // the game's, computed by the map
    std::uint16_t cut_permille = 0; // the house's cut of the price, per mille (the game's)
    std::uint32_t money_delay = 0;  // seconds the seller's money takes to arrive (the game's; 3.3.5a: an hour)
    std::uint32_t mail_expire_in = 0; // seconds the auction house's mails stay once arrived (the game's)

    static void fields(auto& self, auto& io)
    {
        io.u64(self.key, limits::min_key, limits::max_key);
        io.object(self.seller);
        io.enumeration(self.house, AuctionHouse::neutral);
        io.object(self.item);
        io.u32(self.start_bid, 1, max_money);
        io.u32(self.buyout, 0, max_money);
        io.u32(self.duration, 1, 0x7FFFFFFF);
        io.u32(self.deposit, 0, max_money);
        io.u16(self.cut_permille, 0, max_cut_permille);
        io.u32(self.money_delay, 0, 0x7FFFFFFF);
        io.u32(self.mail_expire_in, 0, 0x7FFFFFFF);
    }
    friend bool operator==(AuctionPost const&, AuctionPost const&) = default;
};

// map → the store (dwk, in the bidder's sequence): a bid on an auction at the version the map shows. Reply: the
// bidder's new money. The former bidder is refunded by mail in the same transaction.
struct AuctionBid
{
    static constexpr Opcode opcode{0x1311};
    static constexpr MessageClass message_class = MessageClass::durable_keyed;
    using Reply = EconomyReply;

    std::uint64_t key = 0;
    EconomyParty bidder;
    AuctionHouse house = AuctionHouse::alliance; // where the player stands
    std::uint64_t auction = 1;
    std::uint32_t version = 0; // the auction's, as the map shows it
    std::uint32_t amount = 1;  // the new highest bid (the map checked the game's minimum raise)

    static void fields(auto& self, auto& io)
    {
        io.u64(self.key, limits::min_key, limits::max_key);
        io.object(self.bidder);
        io.enumeration(self.house, AuctionHouse::neutral);
        io.u64(self.auction, 1, 0xFFFFFFFF);
        io.u32(self.version);
        io.u32(self.amount, 1, max_money);
    }
    friend bool operator==(AuctionBid const&, AuctionBid const&) = default;
};

// map → the store (dwk, in the buyer's sequence): the auction bought at its buyout. Reply: the buyer's new money (the
// item comes by mail).
struct AuctionBuyout
{
    static constexpr Opcode opcode{0x1312};
    static constexpr MessageClass message_class = MessageClass::durable_keyed;
    using Reply = EconomyReply;

    std::uint64_t key = 0;
    EconomyParty buyer;
    AuctionHouse house = AuctionHouse::alliance;
    std::uint64_t auction = 1;
    std::uint32_t version = 0;
    std::uint32_t price = 1; // the buyout the map shows

    static void fields(auto& self, auto& io)
    {
        io.u64(self.key, limits::min_key, limits::max_key);
        io.object(self.buyer);
        io.enumeration(self.house, AuctionHouse::neutral);
        io.u64(self.auction, 1, 0xFFFFFFFF);
        io.u32(self.version);
        io.u32(self.price, 1, max_money);
    }
    friend bool operator==(AuctionBuyout const&, AuctionBuyout const&) = default;
};

// map → the store (dwk, in the seller's sequence): the seller takes its auction back. Reply: the seller's new money
// (the cut paid if it had a bidder; the item comes back by mail).
struct AuctionCancel
{
    static constexpr Opcode opcode{0x1313};
    static constexpr MessageClass message_class = MessageClass::durable_keyed;
    using Reply = EconomyReply;

    std::uint64_t key = 0;
    EconomyParty seller;
    std::uint64_t auction = 1;
    std::uint32_t version = 0; // the cut the player accepts depends on the bid of this version

    static void fields(auto& self, auto& io)
    {
        io.u64(self.key, limits::min_key, limits::max_key);
        io.object(self.seller);
        io.u64(self.auction, 1, 0xFFFFFFFF);
        io.u32(self.version);
    }
    friend bool operator==(AuctionCancel const&, AuctionCancel const&) = default;
};

enum class AuctionListResult : std::uint8_t
{
    ok,
    not_found,   // no such character
    not_holder,  // definitive: this process does not hold it at this epoch
    stale_epoch, // definitive
};

struct AuctionListReply
{
    AuctionListResult result = AuctionListResult::ok;
    std::vector<AuctionView> auctions; // oldest first

    static void fields(auto& self, auto& io)
    {
        io.enumeration(self.result, AuctionListResult::stale_epoch);
        io.list(self.auctions, max_auction_list);
    }
    friend bool operator==(AuctionListReply const&, AuctionListReply const&) = default;
};

// map → the store (read): the auctions the character sells, in every house of its realm, from the store's memory after
// the character's last write is committed; only for its holder at that epoch.
struct AuctionListOwner
{
    static constexpr Opcode opcode{0x1314};
    static constexpr MessageClass message_class = MessageClass::read;
    using Reply = AuctionListReply;

    std::uint32_t character = limits::min_character;
    std::uint64_t epoch = 0;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.character, limits::min_character, limits::max_character);
        io.u64(self.epoch);
    }
    friend bool operator==(AuctionListOwner const&, AuctionListOwner const&) = default;
};

// map → the store (read): the auctions the character leads (its bid is the highest), as AuctionListOwner.
struct AuctionListBidder
{
    static constexpr Opcode opcode{0x1315};
    static constexpr MessageClass message_class = MessageClass::read;
    using Reply = AuctionListReply;

    std::uint32_t character = limits::min_character;
    std::uint64_t epoch = 0;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.character, limits::min_character, limits::max_character);
        io.u64(self.epoch);
    }
    friend bool operator==(AuctionListBidder const&, AuctionListBidder const&) = default;
};

// --- 0x1510-0x1512: the mirror of a house --------- ------------------------------------------------------------

struct AuctionSnapshot
{
    AuctionHouse house = AuctionHouse::alliance; // the house served (the Alliance's while one house serves the realm)
    std::uint64_t version = 0;                   // the house's: the next change is version + 1
    std::vector<AuctionView> auctions;           // every auction of the house, by id

    static void fields(auto& self, auto& io)
    {
        io.enumeration(self.house, AuctionHouse::neutral);
        io.u64(self.version);
        io.list(self.auctions, max_auction_snapshot);
    }
    friend bool operator==(AuctionSnapshot const&, AuctionSnapshot const&) = default;
};

// map → the store (read): subscribes to one house of the map's realm (its link's) and gets its snapshot. From then on
// the map receives every AuctionChanged of the house (also those that may overtake the reply: it keeps the ones above
// the snapshot's version). Sent again after every (re)connection, and whenever a version is missing (a gap).
struct AuctionSubscribe
{
    static constexpr Opcode opcode{0x1510};
    static constexpr MessageClass message_class = MessageClass::read;
    using Reply = AuctionSnapshot;

    AuctionHouse house = AuctionHouse::alliance;

    static void fields(auto& self, auto& io) { io.enumeration(self.house, AuctionHouse::neutral); }
    friend bool operator==(AuctionSubscribe const&, AuctionSubscribe const&) = default;
};

// map → the store (state): no more changes of this house.
struct AuctionUnsubscribe
{
    static constexpr Opcode opcode{0x1511};
    static constexpr MessageClass message_class = MessageClass::state;

    AuctionHouse house = AuctionHouse::alliance;

    static void fields(auto& self, auto& io) { io.enumeration(self.house, AuctionHouse::neutral); }
    friend bool operator==(AuctionUnsubscribe const&, AuctionUnsubscribe const&) = default;
};

enum class AuctionChange : std::uint8_t
{
    added,   // `view`: a new auction
    updated, // `view`: a bid (its bid, bidder and version)
    removed, // `auction`: bought, cancelled or ended
};

// the store → the subscribed maps (state): one change of one house, after its commit. `version` is the house's after
// it: the one held plus one applies; older is ignored; a gap makes the map subscribe again (a new snapshot).
struct AuctionChanged
{
    static constexpr Opcode opcode{0x1512};
    static constexpr MessageClass message_class = MessageClass::state;

    AuctionHouse house = AuctionHouse::alliance;
    std::uint64_t version = 1;
    AuctionChange change = AuctionChange::added;
    std::uint64_t auction = 1;
    AuctionView view; // added, updated

    static void fields(auto& self, auto& io)
    {
        io.enumeration(self.house, AuctionHouse::neutral);
        io.u64(self.version, 1, 0xFFFFFFFFFFFFFFFF);
        io.enumeration(self.change, AuctionChange::removed);
        io.u64(self.auction, 1, 0xFFFFFFFF);
        io.object(self.view);
    }
    friend bool operator==(AuctionChanged const&, AuctionChanged const&) = default;
};

// The family, for Registry.h.
using StoreAuctionFamily = TypeList<AuctionView, AuctionPost, AuctionBid, AuctionBuyout, AuctionCancel, AuctionListReply,
    AuctionListOwner, AuctionListBidder, AuctionSnapshot, AuctionSubscribe, AuctionUnsubscribe, AuctionChanged>;

} // namespace msg

[[nodiscard]] constexpr std::string_view to_string(msg::AuctionHouse house) noexcept
{
    switch (house)
    {
    case msg::AuctionHouse::alliance: return "alliance";
    case msg::AuctionHouse::horde: return "horde";
    case msg::AuctionHouse::neutral: return "neutral";
    }
    return "?";
}

} // namespace cm::link
