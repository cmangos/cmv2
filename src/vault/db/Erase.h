// SPDX-License-Identifier: MIT
// A character is erased: nothing of it is left, and it cannot be given back. The deleted ones, once they have been so for long enough
// or when an administrator says so; all those of an account that is erased.
//
//   goes with it      its place, its progress, its lists, its bags and its bank, its letters, what it sells, its offers, its tickets
//   goes elsewhere    what is another's: the offer made for what it sold, what it was sent and had not paid for, or that had not
//                     arrived; its guild and its group go on without it, led by somebody else if it led them
//   stays             the letters it sent, the things it made: they are others'. They name a number that nobody has any more, nor will
//                     ever have again: it reads as somebody unknown
//
// Each is one unit: all of it, or nothing. Not while a map holds it.
#pragma once

#include "vault/db/Characters.h"
#include "vault/db/Economy.h"
#include "vault/db/News.h"
#include "vault/db/Overdue.h"

#include <cm/bytes/Expected.h>
#include <cm/store/Database.h>
#include <cm/store/Error.h>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace cm::vault
{

// What must be said of it, once it is on the disk.
struct Echo
{
    News news;
    std::vector<Told> told;
};

struct Gone
{
    std::int64_t id = 0;
    std::int64_t account = 0;
    std::string name;
};
// `must_be_deleted`: refused (not_deleted) otherwise. in_play: a map holds it.
[[nodiscard]] cm::expected<Gone, Refusal> erase_character(
    store::Database& db, Echo& echo, std::int64_t realm, std::int64_t id, std::int64_t now, bool must_be_deleted);

struct ErasedSome
{
    std::size_t characters = 0;
    bool more = false; // `limit` was not enough: ask again
};
// Those of an account on a realm, the deleted ones too. The first that cannot be erased stops it, and nothing of this call is kept.
[[nodiscard]] cm::expected<ErasedSome, Refusal> erase_account(
    store::Database& db, Echo& echo, std::int64_t realm, std::int64_t account, std::int64_t now, std::int64_t limit = 10);

// How many were deleted at `before` or earlier.
[[nodiscard]] cm::expected<std::int64_t, store::Error> deleted_before(store::Database& db, std::int64_t realm, std::int64_t before);
struct ErasedOld : ErasedSome
{
    std::vector<Damaged> damaged; // they stay as they are
    LookedAt last;
};
// A few of them, the oldest first.
[[nodiscard]] cm::expected<ErasedOld, store::Error> erase_deleted(store::Database& db, Echo& echo, std::int64_t realm, std::int64_t before,
    std::int64_t now, LookedAt const& after = {}, std::int64_t limit = 10);

} // namespace cm::vault
