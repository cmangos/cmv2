// SPDX-License-Identifier: MIT
// Counters that survive a crash, for the ids that must never be given twice: taken inside the transaction that uses the
// number, so that a transaction undone gives its number back, and one committed never sees it again.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/store/Database.h>
#include <cm/store/Error.h>
#include <cm/store/Tables.h>

#include <cstdint>
#include <optional>
#include <string_view>

namespace cm::store
{

// The table, one statement (for a test's or a service's schema migration; the generated `0001` has the same).
[[nodiscard]] Table counter_table();

// In the caller's write transaction: the next value of `name` (1 the first time), recorded as given.
[[nodiscard]] cm::expected<std::int64_t, Error> next_counter(Database& db, std::string_view name);

// The last value given of `name`; nothing when none was.
[[nodiscard]] cm::expected<std::optional<std::int64_t>, Error> last_counter(Database& db, std::string_view name);

} // namespace cm::store
