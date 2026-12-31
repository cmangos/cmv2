// SPDX-License-Identifier: MIT
#include "vault/db/Leases.h"

#include <cm/link/Limits.h>
#include <cm/link/Text.h>
#include <cm/store/Units.h>

#include <format>
#include <string>

namespace cm::vault
{

namespace
{

// The zone is not known there: its map finds it. In this order, for an engine that reads what it has just set.
constexpr std::string_view to_where_it_comes_back =
    "UPDATE character_place SET map_id = return_map_id, zone_id = 0, pos_x = return_x, pos_y = return_y, pos_z = return_z, "
    "orientation = return_o, instance_id = NULL, return_map_id = NULL, return_x = NULL, return_y = NULL, return_z = NULL, "
    "return_o = NULL, transport_guid = NULL, transport_x = NULL, transport_y = NULL, transport_z = NULL, transport_o = NULL WHERE return_map_id IS NOT NULL AND character_id ";

cm::expected<void, store::Error> done(cm::expected<int, store::Error> const& result)
{
    return result.transform([](int) {});
}

} // namespace

cm::expected<Lease, store::Error> find_lease(store::Database& db, std::int64_t character)
{
    Lease out;
    auto const read = store::each_row(
        db.query("SELECT epoch, last_seq, needs_full, process_id, set_aside_at FROM character_lease WHERE character_id = ?", character),
        [&](store::Statement const& row) {
            out = {from_db(row.int64(0)), static_cast<Seq>(row.int64(1)), row.int64(2) != 0, from_db(row.optional_int64(3).value_or(0)),
                !row.is_null(4)};
        });
    if (!read)
        return cm::unexpected(read.error());
    return out;
}

cm::expected<std::optional<Epoch>, store::Error> take(
    store::Database& db, std::int64_t realm, std::int64_t character, ProcessId process, std::int64_t now)
{
    auto const there = db.scalar_int64(
        "SELECT 1 FROM character_identity WHERE character_id = ? AND realm_id = ? AND deleted_at IS NULL AND must_rename = 0", character, realm);
    if (!there)
        return cm::unexpected(there.error());
    auto const lease = find_lease(db, character);
    if (!lease)
        return cm::unexpected(lease.error());
    if (!there->has_value() || lease->set_aside)
        return std::optional<Epoch>{};
    // It played, and nobody saw it leave: when that was is not known.
    if (lease->last_seq > 0)
        if (auto const forgotten = done(db.exec("UPDATE character_progress SET logout_at = NULL WHERE character_id = ? AND logout_at < "
                                                "(SELECT granted_at FROM character_lease WHERE character_id = ?)", character, character));
            !forgotten)
            return cm::unexpected(forgotten.error());
    auto const epoch = lease->epoch + 1;
    auto const written = db.upsert("character_lease", "character_id", "epoch, last_seq, needs_full, process_id, granted_at", character,
        to_db(epoch), 0, 0, to_db(process), now);
    if (!written)
        return cm::unexpected(written.error());
    return epoch;
}

cm::expected<void, store::Error> free_leases(store::Database& db, std::span<HeldBy const> held, Left left)
{
    for (auto const& one : held)
    {
        auto const freed =
            db.exec("UPDATE character_lease SET process_id = NULL WHERE character_id = ? AND process_id = ? AND epoch = ?", one.character,
                to_db(one.process), to_db(one.epoch));
        if (!freed)
            return cm::unexpected(freed.error());
        if (*freed == 0 || left == Left::where_it_is)
            continue;
        if (auto const moved = done(db.exec(std::format("{}= ?", to_where_it_comes_back), one.character)); !moved)
            return moved;
    }
    return {};
}

cm::expected<std::size_t, store::Error> begin_era(store::Database& db)
{
    return store::atomically(db, [&]() -> cm::expected<std::size_t, store::Error> {
        // Whether the maps fell too is not known: as if they had.
        if (auto const moved = db.exec(std::format(
                "{}IN (SELECT character_id FROM character_lease WHERE process_id IS NOT NULL)", to_where_it_comes_back));
            !moved)
            return cm::unexpected(moved.error());
        // Nor when they left, for those that played (take() looks at the others).
        if (auto const forgotten = db.exec("UPDATE character_progress SET logout_at = NULL WHERE character_id IN "
                                           "(SELECT character_id FROM character_lease WHERE process_id IS NOT NULL AND last_seq > 0)");
            !forgotten)
            return cm::unexpected(forgotten.error());
        auto const freed = db.exec(
            "UPDATE character_lease SET process_id = NULL, epoch = epoch + 1, last_seq = 0, needs_full = 0 WHERE process_id IS NOT NULL");
        if (!freed)
            return cm::unexpected(freed.error());
        return static_cast<std::size_t>(*freed);
    });
}

cm::expected<void, store::Error> set_aside(store::Database& db, std::int64_t character, std::string_view why, std::int64_t now)
{
    return done(db.upsert("character_lease", "character_id", "set_aside_at, set_aside_why, process_id", character, now,
        link::sanitize_text(why, link::limits::text), std::nullopt));
}

cm::expected<Character, Refusal> put_back(store::Database& db, std::int64_t realm, std::int64_t id)
{
    auto found = find_character(db, realm, id);
    if (!found)
        return found;
    auto const changed = db.exec(
        "UPDATE character_lease SET set_aside_at = NULL, set_aside_why = NULL WHERE character_id = ? AND set_aside_at IS NOT NULL", id);
    if (!changed)
        return cm::unexpected(Refusal{.why = Refusal::Why::database, .problem = {}, .error = changed.error()});
    if (*changed == 0)
        return cm::unexpected(Refusal{.why = Refusal::Why::not_aside, .problem = {}, .error = {}});
    return found;
}

} // namespace cm::vault
