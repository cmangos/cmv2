// SPDX-License-Identifier: MIT
// The numbers of what is never the same thing twice: an item, a mail, a text. One that was given is not given again, whether it was
// used or not; those of a transaction that is undone were not given.
//
// A map makes items without asking for each: it is given a range beforehand, on the disk before it hears of it (reserve_ids), and an
// item that it says is new has a number of its own ranges. What it did not use when it ends is skipped for good.
//
// In the writer's transactions. Unique in a database, for all its realms.
#pragma once

#include "vault/db/Leases.h"

#include <cm/bytes/Expected.h>
#include <cm/link/msg/StoreMap.h>
#include <cm/store/Database.h>
#include <cm/store/Error.h>

#include <cstdint>
#include <optional>

namespace cm::vault
{

enum class IdKind : std::uint8_t // in the database: a number never changes
{
    item = 2,
    mail = 3,
    auction = 4,
    guild = 5,
    group = 7,
    pet = 8,
    ticket = 12,
    calendar_event = 13,
    text = 17,
    calendar_invite = 19,
    corpse = 20,
};

// The first of `count` numbers that follow each other; nothing when the kind has none left (it never starts again).
[[nodiscard]] cm::expected<std::optional<std::int64_t>, store::Error> take_ids(store::Database& db, IdKind kind, std::int64_t count = 1);

[[nodiscard]] cm::expected<link::msg::IdRange, store::Error> reserve_ids(
    store::Database& db, ProcessId process, link::msg::ReserveKind kind, std::uint32_t count, std::int64_t now);
[[nodiscard]] cm::expected<bool, store::Error> in_reserve(store::Database& db, ProcessId process, IdKind kind, std::int64_t id);
// The map is gone for good.
[[nodiscard]] cm::expected<void, store::Error> forget_reserves(store::Database& db, ProcessId process);

} // namespace cm::vault
