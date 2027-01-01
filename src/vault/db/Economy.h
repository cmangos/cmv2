// SPDX-License-Identifier: MIT
// What a map asks for a character it holds, and that only the store can do, because somebody else is concerned: a mail to someone who
// may be anywhere, a bid on what another sells. The map changes nothing before the answer.
//
//   its number     such an action takes the next number of the character, as a save does (Saves.h), refused or not; what was saved
//                  before is under it. A number that does not follow: nothing is done
//   the items      each one named is where the map thinks, with as many in it
//   the action     what it is about is checked again here, whatever the map shows
//   the account    the money of the character, and of the mails and auctions the action touches, is counted before and after: what is missing is
//                  exactly the price said to be paid, or nothing of it is kept
//
// All in one transaction. Items change place, or go on another of their kind, and are never made here (Items.h).
#pragma once

#include "vault/db/Items.h"
#include "vault/db/Saves.h"

#include <cm/bytes/Expected.h>
#include <cm/link/msg/StoreEconomy.h>
#include <cm/link/msg/StoreMail.h>
#include <cm/store/Database.h>
#include <cm/store/Error.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace cm::vault
{

// Something for somebody else, if a map has him. If none has: he is told when he comes.
struct Told
{
    std::uint32_t character = 0;
    std::int64_t mail = 0;
    std::uint32_t from = 0; // 0: nobody
    std::int64_t arrives_at = 0;
    // Of an auction: `mail` is its number, `amount` what was offered or paid, `entry` what was sold.
    link::msg::NoticeKind kind = link::msg::NoticeKind::new_mail;
    std::uint32_t amount = 0;
    std::int32_t entry = 0;

    [[nodiscard]] bool operator==(Told const&) const = default;
};

struct Acted
{
    link::msg::EconomyReply reply;
    std::vector<Told> told;
};

struct Acting
{
    MapOf map;
    std::uint32_t character = 0;
    std::int64_t money = 0;
    std::int64_t now = 0;
};

struct Effects
{
    std::int64_t money = 0; // the character's: what it gets, or pays (negative)
    std::int64_t price = 0; // paid to nobody
    struct Move
    {
        std::int64_t item = 0;
        ItemPlace to;
    };
    std::vector<Move> moves;
    struct Stack // all of one goes on another, which the character has: it is no more
    {
        std::int64_t item = 0;
        std::int64_t onto = 0;
    };
    std::vector<Stack> stacks{};
    std::vector<std::int64_t> mails; // whose money may have changed, besides the one the action is about
    std::vector<std::int64_t> auctions{}; // likewise
    std::int64_t record = 0;         // what it made
    std::vector<Told> told;
};

struct Refused
{
    std::optional<store::Error> error; // the database's own: nothing at all is kept, not even the number
    link::msg::EconomyResult result = link::msg::EconomyResult::invalid;
    std::string why;
};

struct Action
{
    link::msg::EconomyParty by;
    std::int64_t mail = 0; // the one it is about; 0: none yet
    std::int64_t auction = 0; // likewise
    std::vector<link::msg::ItemExpected> items;
    std::function<cm::expected<Effects, Refused>(store::Database&, Acting const&)> work;
};

// Who reads what is a character's: only the map that holds it.
enum class Reads : std::uint8_t
{
    yes,
    not_found,
    not_holder,
    stale_epoch,
};
[[nodiscard]] cm::expected<Reads, store::Error> may_read(store::Database& db, MapOf const& map, std::uint32_t character, Epoch epoch);

[[nodiscard]] cm::expected<Acted, store::Error> act(store::Database& db, MapOf const& map, Action const& action, std::int64_t now);

} // namespace cm::vault
