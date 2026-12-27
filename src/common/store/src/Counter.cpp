// SPDX-License-Identifier: MIT
#include <cm/store/Counter.h>

namespace cm::store
{

Table counter_table()
{
    return table("counter", {text("counter_name", 64).primary_key(), integer("value")});
}

cm::expected<std::int64_t, Error> next_counter(Database& db, std::string_view name)
{
    if (!db.in_transaction())
        return cm::unexpected(Error{ErrorKind::sql, 0, "a counter is taken inside the write transaction that uses it"});
    auto written = db.exec("UPDATE counter SET value = value + 1 WHERE counter_name = ?", name);
    if (written && *written == 0)
        written = db.exec("INSERT INTO counter (counter_name, value) VALUES (?, 1)", name);
    if (!written)
        return cm::unexpected(written.error());
    auto const last = last_counter(db, name);
    if (!last)
        return cm::unexpected(last.error());
    auto const& value = *last;
    if (!value)
        return cm::unexpected(Error{ErrorKind::sql, 0, "the counter vanished in its own transaction"});
    return *value;
}

cm::expected<std::optional<std::int64_t>, Error> last_counter(Database& db, std::string_view name)
{
    return db.scalar_int64("SELECT value FROM counter WHERE counter_name = ?", name);
}

} // namespace cm::store
