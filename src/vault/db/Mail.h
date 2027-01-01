// SPDX-License-Identifier: MIT
// The mail. A letter is a row, with a text, money, a price to pay for what is in it (cash on delivery), and it holds items as a
// character does (Items.h).
//
//   sent          the money and the items leave the sender for the letter, the postage is lost to all
//   taken         by who receives it, once it has arrived: an item (its price, if there is one, goes to the sender in a letter of its
//                 own, and nothing else in this one has a price any more), or the money
//   returned      the same letter, back to the player who sent it with what is still in it, once only
//   deleted       once nothing is left in it, or with what is in it if who receives it says so, and owes nothing for it
//   too old       it goes back by itself as if it was returned, if it can and if something is left in it; otherwise it is gone, with
//                 what was in it
//
// The auction house writes letters too (Auctions.h), which nobody sent: they never go back.
//
// Each of the first four is asked by the map that holds the character (Economy.h). The rules that change with the version of the
// game come with the request: how many items, how full a mailbox, the postage, the delays.
#pragma once

#include "vault/db/Economy.h"
#include "vault/db/Overdue.h"

#include <cm/bytes/Expected.h>
#include <cm/link/msg/StoreAuction.h>
#include <cm/link/msg/StoreMail.h>
#include <cm/store/Database.h>
#include <cm/store/Error.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace cm::vault
{

[[nodiscard]] cm::expected<Acted, store::Error> mail(
    store::Database& db, MapOf const& map, link::msg::MailSend const& wanted, std::int64_t now);
[[nodiscard]] cm::expected<Acted, store::Error> mail(
    store::Database& db, MapOf const& map, link::msg::MailTakeItem const& wanted, std::int64_t now);
[[nodiscard]] cm::expected<Acted, store::Error> mail(
    store::Database& db, MapOf const& map, link::msg::MailTakeMoney const& wanted, std::int64_t now);
[[nodiscard]] cm::expected<Acted, store::Error> mail(
    store::Database& db, MapOf const& map, link::msg::MailRead const& wanted, std::int64_t now);
[[nodiscard]] cm::expected<Acted, store::Error> mail(
    store::Database& db, MapOf const& map, link::msg::MailReturn const& wanted, std::int64_t now);
[[nodiscard]] cm::expected<Acted, store::Error> mail(
    store::Database& db, MapOf const& map, link::msg::MailDelete const& wanted, std::int64_t now);

// From the auction house `house`: its number. What is in it is put there afterwards.
struct HouseLetter
{
    std::int64_t realm = 0;
    std::int64_t receiver = 0;
    link::msg::AuctionHouse house = link::msg::AuctionHouse::alliance;
    std::string subject;
    std::int64_t money = 0;
    std::int64_t deliver_at = 0;
    std::int64_t expire_at = 0;
};
[[nodiscard]] cm::expected<std::int64_t, Refused> put_letter(store::Database& db, HouseLetter const& wanted);

// A part of erasing a character (Erase.h), once its auctions are over. Its letters go with what is in them, but for what is not its
// own yet, which goes back to who sent it: what it would have had to pay for, and what has not arrived. What it sent stays with who
// has it, less what was never paid for. Who is told.
[[nodiscard]] cm::expected<std::vector<Told>, store::Error> erase_mail(store::Database& db, std::int64_t character, std::int64_t now);

// --- Reads only ---

// What has arrived, the last one first.
[[nodiscard]] cm::expected<link::msg::MailListReply, store::Error> mailbox(
    store::Database& db, MapOf const& map, link::msg::MailList const& wanted, std::int64_t now);
[[nodiscard]] cm::expected<link::msg::MailSummary, store::Error> mail_summary(store::Database& db, std::int64_t character, std::int64_t now);
// The same, and whose letters are not read yet, or are on their way. For who holds it: anyone else has nothing.
[[nodiscard]] cm::expected<link::msg::MailSummary, store::Error> mail_pending(
    store::Database& db, MapOf const& map, link::msg::MailPending const& wanted, std::int64_t now);
[[nodiscard]] cm::expected<link::msg::ItemTextReply, store::Error> item_text(store::Database& db, std::int64_t realm, std::int64_t text);

// --- Too old ---

struct TooOld
{
    std::size_t returned = 0;
    std::size_t gone = 0;
    std::vector<Told> told;
    std::vector<Damaged> damaged; // they stay as they are
    LookedAt last;
    bool more = false; // `limit` was not enough: go on after `last`
};
[[nodiscard]] cm::expected<bool, store::Error> some_are_too_old(store::Database& db, std::int64_t realm, std::int64_t now);
[[nodiscard]] cm::expected<TooOld, store::Error> clear_too_old(
    store::Database& db, std::int64_t realm, std::int64_t now, LookedAt const& after = {}, std::int64_t limit = 500);

} // namespace cm::vault
