// SPDX-License-Identifier: MIT
#include "login/db/Trash.h"

#include <cm/store/Units.h>

namespace cm::login::db
{

namespace
{

cm::expected<void, store::Error> done(cm::expected<int, store::Error> const& result)
{
    return result.transform([](int) {});
}

} // namespace

cm::expected<void, store::Error> put_in_trash(store::Database& db, std::int64_t account_id, std::int64_t now)
{
    return done(db.exec("UPDATE account SET deleted_at = ? WHERE account_id = ? AND deleted_at IS NULL", now, account_id));
}

cm::expected<void, store::Error> take_from_trash(store::Database& db, std::int64_t account_id)
{
    return done(db.exec("UPDATE account SET deleted_at = NULL WHERE account_id = ? AND is_erasing = 0", account_id));
}

cm::expected<void, store::Error> mark_to_erase(store::Database& db, std::int64_t account_id, std::int64_t now)
{
    return put_in_trash(db, account_id, now).and_then([&] {
        return done(db.exec("UPDATE account SET is_erasing = 1 WHERE account_id = ?", account_id));
    });
}

cm::expected<std::int64_t, store::Error> mark_old_ones(store::Database& db, std::int64_t before)
{
    auto const count = db.scalar_int64("SELECT count(*) FROM account WHERE deleted_at <= ? AND is_erasing = 0", before);
    if (!count)
        return cm::unexpected(count.error());
    return done(db.exec("UPDATE account SET is_erasing = 1 WHERE deleted_at <= ? AND is_erasing = 0", before)).transform([&] {
        return count->value_or(0);
    });
}

cm::expected<std::vector<Leaving>, store::Error> leaving(store::Database& db, std::int64_t before)
{
    std::vector<Leaving> out;
    auto const read = store::each_row(db.query("SELECT account_id, username, is_erasing FROM account WHERE deleted_at IS NOT NULL AND "
                                               "(is_erasing = 1 OR deleted_at <= ?) ORDER BY deleted_at, account_id",
                                          before),
        [&](store::Statement const& row) { out.push_back({row.int64(0), row.text(1), row.int64(2) != 0}); });
    if (!read)
        return cm::unexpected(read.error());
    return out;
}

cm::expected<bool, store::Error> erase_account(store::Database& db, std::int64_t account_id)
{
    return db.exec("DELETE FROM account WHERE account_id = ? AND is_erasing = 1", account_id).transform([](int rows) { return rows != 0; });
}

} // namespace cm::login::db
