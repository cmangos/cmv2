// SPDX-License-Identifier: MIT
#include "vault/db/Ids.h"

#include <cstddef>
#include <limits>

namespace cm::vault
{

namespace
{

std::int64_t last_of(IdKind kind)
{
    switch (kind)
    {
    case IdKind::item: return std::int64_t{link::msg::max_item_id};
    case IdKind::mail:
    case IdKind::auction:
    case IdKind::guild:
    case IdKind::group:
    case IdKind::pet:
    case IdKind::ticket:
    case IdKind::calendar_event:
    case IdKind::calendar_invite:
    case IdKind::text:
    case IdKind::corpse: break;
    }
    return std::numeric_limits<std::uint32_t>::max(); // the clients see them
}

IdKind kind_of(link::msg::ReserveKind kind)
{
    switch (kind)
    {
    case link::msg::ReserveKind::pet: return IdKind::pet;
    case link::msg::ReserveKind::corpse: return IdKind::corpse;
    case link::msg::ReserveKind::item: break;
    }
    return IdKind::item;
}

} // namespace

cm::expected<std::optional<std::int64_t>, store::Error> take_ids(store::Database& db, IdKind kind, std::int64_t count)
{
    auto const next = db.scalar_int64("SELECT next_value FROM high_mark WHERE kind = ?", kind);
    if (!next)
        return cm::unexpected(next.error());
    auto const first = next->value_or(1);
    auto const last = last_of(kind);
    if (count < 1 || first > last || count - 1 > last - first)
        return std::optional<std::int64_t>{};
    if (auto const raised = db.upsert("high_mark", "kind", "next_value", kind, first + count); !raised)
        return cm::unexpected(raised.error());
    return first;
}

cm::expected<link::msg::IdRange, store::Error> reserve_ids(
    store::Database& db, ProcessId process, link::msg::ReserveKind kind, std::uint32_t count, std::int64_t now)
{
    using link::msg::IdResult;
    if (count < 1 || count > link::msg::max_id_reserve)
        return link::msg::IdRange{IdResult::not_allowed, 0, 0};
    auto const taken = take_ids(db, kind_of(kind), count);
    if (!taken)
        return cm::unexpected(taken.error());
    auto const& first = *taken;
    if (!first)
        return link::msg::IdRange{IdResult::exhausted, 0, 0};
    auto const last = *first + count - 1;
    auto const written = db.exec("INSERT INTO id_reserve (process_id, kind, first_id, last_id, given_at) VALUES (?, ?, ?, ?, ?)",
        to_db(process), kind_of(kind), *first, last, now);
    if (!written)
        return cm::unexpected(written.error());
    return link::msg::IdRange{IdResult::ok, from_db(*first), from_db(last)};
}

cm::expected<bool, store::Error> in_reserve(store::Database& db, ProcessId process, IdKind kind, std::int64_t id)
{
    auto const last = db.scalar_int64("SELECT last_id FROM id_reserve WHERE process_id = ? AND kind = ? AND first_id <= ? ORDER BY "
                                      "first_id DESC LIMIT 1",
        to_db(process), kind, id);
    if (!last)
        return cm::unexpected(last.error());
    return last->value_or(-1) >= id;
}

cm::expected<void, store::Error> forget_reserves(store::Database& db, ProcessId process)
{
    return db.exec("DELETE FROM id_reserve WHERE process_id = ?", to_db(process)).transform([](int) {});
}

} // namespace cm::vault
