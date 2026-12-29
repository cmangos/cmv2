// SPDX-License-Identifier: MIT
// The auction house, as far as money and items go. An auction holds its item as a mail does (Items.h), its deposit, and the highest
// offer. What it gives back always goes by mail:
//
//   posted        the item and the deposit leave the seller for the auction
//   bid           the offer goes into the auction; the one before comes out, to who made it. The same bidder pays the difference only
//   bought out    the item to the buyer; the price and the deposit, less the cut, to the seller, after the delay of the house; the offer
//                 there was to who made it
//   cancelled     the item to the seller, the offer to who made it. The deposit is lost, and the cut too if there was an offer
//   over          with an offer, as if bought out at it. Without: the item to the seller, the deposit is lost
//
// The first four are asked by the map that holds the character (Economy.h), for the auction as it shows it: at another version nothing
// is done. The last comes by itself. The rules of the game come with the request, and stay with the auction: the deposit, the cut, how
// long, the delay, how long the letters stay; and the map says which house, and what a new offer must be at least.
//
// Whoever gets a letter may be deleted by then: it waits with the rest of what he had.
//
// The subject of a letter is for the game to turn into words: "auction:<what>:<auction>:<item entry>:<count>:<amount>:<buyout>:
// <deposit>:<cut>", <what> one of outbid, won, sold, expired, cancelled.
#pragma once

#include "vault/db/Economy.h"
#include "vault/db/Overdue.h"

#include <cm/bytes/Expected.h>
#include <cm/link/msg/StoreAuction.h>
#include <cm/store/Database.h>
#include <cm/store/Error.h>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace cm::vault
{

[[nodiscard]] cm::expected<Acted, store::Error> auction(
    store::Database& db, MapOf const& map, link::msg::AuctionPost const& wanted, std::int64_t now);
[[nodiscard]] cm::expected<Acted, store::Error> auction(
    store::Database& db, MapOf const& map, link::msg::AuctionBid const& wanted, std::int64_t now);
[[nodiscard]] cm::expected<Acted, store::Error> auction(
    store::Database& db, MapOf const& map, link::msg::AuctionBuyout const& wanted, std::int64_t now);
[[nodiscard]] cm::expected<Acted, store::Error> auction(
    store::Database& db, MapOf const& map, link::msg::AuctionCancel const& wanted, std::int64_t now);

// A part of erasing a character (Erase.h). What is over ends as it should. What it sells goes with it, and whoever made an offer gets
// it back; its own offers go with it, and the auction waits for another. Who is told.
[[nodiscard]] cm::expected<std::vector<Told>, store::Error> erase_auctions(store::Database& db, std::int64_t character, std::int64_t now);

// --- Reads only: those a character sells, those it offers the most for; the oldest first ---

[[nodiscard]] cm::expected<link::msg::AuctionListReply, store::Error> auctions_of(
    store::Database& db, MapOf const& map, link::msg::AuctionListOwner const& wanted, std::int64_t now);
[[nodiscard]] cm::expected<link::msg::AuctionListReply, store::Error> auctions_of(
    store::Database& db, MapOf const& map, link::msg::AuctionListBidder const& wanted, std::int64_t now);

// --- Over ---

struct AuctionsOver
{
    std::size_t sold = 0;
    std::size_t unsold = 0;
    std::vector<Told> told;
    std::vector<Damaged> damaged; // they stay as they are
    LookedAt last;
    bool more = false; // `limit` was not enough: go on after `last`
};
[[nodiscard]] cm::expected<bool, store::Error> some_auctions_are_over(store::Database& db, std::int64_t realm, std::int64_t now);
[[nodiscard]] cm::expected<AuctionsOver, store::Error> end_auctions(
    store::Database& db, std::int64_t realm, std::int64_t now, LookedAt const& after = {}, std::int64_t limit = 100);

} // namespace cm::vault
