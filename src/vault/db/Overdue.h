// SPDX-License-Identifier: MIT
// What the clock ends a few at a time: letters that are too old, auctions that are over. Each is a part of its own: one that the
// database refuses, because something of it is missing, stays as it is and is named, and the others are done.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/store/Database.h>
#include <cm/store/Error.h>
#include <cm/store/Units.h>

#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace cm::vault
{

// The last one looked at: the next few are those behind it, so that what stays there is not looked at again and again.
struct LookedAt
{
    std::int64_t expire_at = std::numeric_limits<std::int64_t>::min();
    std::int64_t id = 0;
};

struct Damaged
{
    std::int64_t id = 0;
    std::string why;

    [[nodiscard]] bool operator==(Damaged const&) const = default;
};

// `work` (→ cm::expected<void, store::Error>) on one of them. Nothing: done. What is wrong with it: nothing was changed. An error is
// the database's own, not the fault of this one.
template <class F>
cm::expected<std::optional<std::string>, store::Error> done_or_damaged(store::Database& db, F&& work)
{
    auto const done = store::atomically(db, std::forward<F>(work));
    if (done)
        return std::nullopt;
    if (done.error().kind == store::ErrorKind::constraint)
        return done.error().message;
    return cm::unexpected(done.error());
}

} // namespace cm::vault
