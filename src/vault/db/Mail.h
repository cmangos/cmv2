// SPDX-License-Identifier: MIT
// The mail. A letter is a row, with a text, money, a price to pay for what is in it (cash on delivery), and it holds items as a
// character does (Items.h).
//
//   sent          the money and the items leave the sender for the letter, the postage is lost to all
//   taken         by who receives it, once it has arrived: an item (its price, if there is one, goes to the sender in a letter of its
//                 own, and nothing else in this one has a price any more), or the money
//   returned      the same letter, back to the player who sent it with what is still in it, once only
//   deleted       once nothing is left in it
//   too old       it goes back by itself as if it was returned, if it can and if something is left in it; otherwise it is gone, with
//                 what was in it
//
// Each of the first four is asked by the map that holds the character (Economy.h). The rules that change with the version of the
// game come with the request: how many items, how full a mailbox, the postage, the delays.
#pragma once

#include "vault/db/Economy.h"

#include <cm/bytes/Expected.h>
#include <cm/link/msg/StoreMail.h>
#include <cm/store/Database.h>
#include <cm/store/Error.h>

#include <cstddef>
#include <cstdint>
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

// --- Reads only ---

// What has arrived, the oldest first.
[[nodiscard]] cm::expected<link::msg::MailListReply, store::Error> mailbox(
    store::Database& db, MapOf const& map, link::msg::MailList const& wanted, std::int64_t now);
[[nodiscard]] cm::expected<link::msg::MailSummary, store::Error> mail_summary(store::Database& db, std::int64_t character, std::int64_t now);
[[nodiscard]] cm::expected<link::msg::ItemTextReply, store::Error> item_text(store::Database& db, std::int64_t realm, std::int64_t text);

// --- Too old ---

struct TooOld
{
    std::size_t returned = 0;
    std::size_t gone = 0;
    std::vector<Told> told;
    bool more = false; // `limit` was not enough
};
[[nodiscard]] cm::expected<bool, store::Error> some_are_too_old(store::Database& db, std::int64_t realm, std::int64_t now);
[[nodiscard]] cm::expected<TooOld, store::Error> clear_too_old(
    store::Database& db, std::int64_t realm, std::int64_t now, std::int64_t limit = 500);

} // namespace cm::vault
