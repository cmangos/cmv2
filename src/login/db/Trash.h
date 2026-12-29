// SPDX-License-Identifier: MIT
// How an account goes away:
//
//   deleted     it is in the trash: nobody logs in with it, its name and those of its characters stay taken. It can be given back
//   erased      once it has been there for account.trash_days, or when an administrator says so. First it is marked: it cannot be
//               given back any more. Then the store erases its characters on every realm; its row goes last, with its bans and its
//               logons, once the store said that nothing is left (server/Trash.h). Whatever falls meanwhile, the mark is still there,
//               and all of it is asked again
//
// In the caller's write transaction, except what reads.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/store/Database.h>
#include <cm/store/Error.h>

#include <cstdint>
#include <string>
#include <vector>

namespace cm::login::db
{

inline constexpr std::int64_t seconds_a_day = 86'400;

[[nodiscard]] cm::expected<void, store::Error> put_in_trash(store::Database& db, std::int64_t account_id, std::int64_t now);
// Not one that is marked: the caller looked.
[[nodiscard]] cm::expected<void, store::Error> take_from_trash(store::Database& db, std::int64_t account_id);

// Marks it, in the trash or not.
[[nodiscard]] cm::expected<void, store::Error> mark_to_erase(store::Database& db, std::int64_t account_id, std::int64_t now);
// Marks those put in the trash at `before` or earlier; how many were not yet.
[[nodiscard]] cm::expected<std::int64_t, store::Error> mark_old_ones(store::Database& db, std::int64_t before);

struct Leaving
{
    std::int64_t id = 0;
    std::string name;
    bool marked = false; // false: only old enough to be

    [[nodiscard]] bool operator==(Leaving const&) const = default;
};
// Those that are marked, and those that were put in the trash at `before` or earlier. The oldest first.
[[nodiscard]] cm::expected<std::vector<Leaving>, store::Error> leaving(store::Database& db, std::int64_t before);

// Its row, its bans and its logons: only a marked one, whose characters are gone. False: there is none.
[[nodiscard]] cm::expected<bool, store::Error> erase_account(store::Database& db, std::int64_t account_id);

} // namespace cm::login::db
