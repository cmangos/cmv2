// SPDX-License-Identifier: MIT
// Who holds a character: one map at most, under an epoch that goes up each time it is given. Only that map writes it (Saves.h);
// an earlier one that comes back late carries an older epoch, and is refused for good.
//
//   take          epoch + 1, writes numbered from 1 again. Whoever held it before does not any more
//   free_leases   given back without a last write: the map is gone, or never loaded it
//   begin_era     every start of the store: nobody holds anything any more
//   set_aside     a map sent what this character cannot hold: nobody takes it until an administrator looks (put_back)
//
// The row is the truth: what a write may do is decided against it, in the transaction of that write. In the writer's transactions,
// except find_lease.
#pragma once

#include "vault/db/Characters.h"

#include <cm/bytes/Expected.h>
#include <cm/link/Durable.h>
#include <cm/store/Database.h>
#include <cm/store/Error.h>

#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace cm::vault
{

using ProcessId = std::uint64_t; // of a map; 0: none
using link::Epoch;
using link::Seq;

// A process id, or an epoch, in the signed integers of a database: the same bits.
[[nodiscard]] constexpr std::int64_t to_db(std::uint64_t value) noexcept
{
    return std::bit_cast<std::int64_t>(value);
}
[[nodiscard]] constexpr std::uint64_t from_db(std::int64_t value) noexcept
{
    return std::bit_cast<std::uint64_t>(value);
}

struct Lease
{
    Epoch epoch = 0;
    Seq last_seq = 0;        // the last write applied under it
    bool needs_full = false; // one was missing: nothing but the whole character is taken now
    ProcessId process = 0;   // 0: free
    bool set_aside = false;

    [[nodiscard]] bool operator==(Lease const&) const = default;
};

// All free when no map ever held it. Whether the character exists is not said.
[[nodiscard]] cm::expected<Lease, store::Error> find_lease(store::Database& db, std::int64_t character);

// The epoch it is held under from now on; nothing when it cannot be: another realm's, deleted, set aside,
// waiting for another name.
[[nodiscard]] cm::expected<std::optional<Epoch>, store::Error> take(
    store::Database& db, std::int64_t realm, std::int64_t character, ProcessId process, std::int64_t now);

struct HeldBy
{
    std::int64_t character = 0;
    ProcessId process = 0;
    Epoch epoch = 0;

    [[nodiscard]] bool operator==(HeldBy const&) const = default;
};

enum class Left : std::uint8_t
{
    where_it_is,
    where_it_comes_back, // its map fell, and the instance with it: to its entrance
};

// Those that are still held so; the others stay as they are.
[[nodiscard]] cm::expected<void, store::Error> free_leases(store::Database& db, std::span<HeldBy const> held, Left left);

// How many were held. A write from before carries an older epoch from now on.
[[nodiscard]] cm::expected<std::size_t, store::Error> begin_era(store::Database& db);

[[nodiscard]] cm::expected<void, store::Error> set_aside(
    store::Database& db, std::int64_t character, std::string_view why, std::int64_t now);
// It can be played again, as its last good write left it. Refused (not_aside) when it could already.
[[nodiscard]] cm::expected<Character, Refusal> put_back(store::Database& db, std::int64_t realm, std::int64_t id);

} // namespace cm::vault
