// SPDX-License-Identifier: MIT
// Writes that go together, and the rows of a query one by one: what every service does with its database.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/store/Database.h>
#include <cm/store/Error.h>

#include <functional>
#include <type_traits>
#include <utility>

namespace cm::store
{

// --- All or nothing ---

namespace detail
{
[[nodiscard]] cm::expected<void, Error> begin_part(Database& db);
void undo_part(Database& db) noexcept;
[[nodiscard]] cm::expected<void, Error> end_part(Database& db);
} // namespace detail

// Runs `body` (→ cm::expected<T, E>) as one unit, undone when it fails: in its own transaction, or as a part of the one already
// open (a job of the writer runs inside its batch's). `to_error` turns a Error into the body's error.
template <class F, class ToError>
auto atomically(Database& db, F&& body, ToError&& to_error) -> std::invoke_result_t<F&>
{
    using R = std::invoke_result_t<F&>;
    if (!db.in_transaction())
    {
        auto tx = db.begin();
        if (!tx)
            return R{cm::unexpected(to_error(tx.error()))};
        auto result = std::invoke(body);
        if (!result)
            return result; // undone by the destructor
        if (auto const committed = tx->commit(); !committed)
            return R{cm::unexpected(to_error(committed.error()))};
        return result;
    }
    if (auto const begun = detail::begin_part(db); !begun)
        return R{cm::unexpected(to_error(begun.error()))};
    auto result = std::invoke(body);
    if (!result)
    {
        detail::undo_part(db);
        return result;
    }
    if (auto const ended = detail::end_part(db); !ended)
        return R{cm::unexpected(to_error(ended.error()))};
    return result;
}

// The same for a body whose error is a Error.
template <class F>
auto atomically(Database& db, F&& body) -> std::invoke_result_t<F&>
{
    return atomically(db, std::forward<F>(body), [](Error const& error) { return error; });
}

// --- Rows ---

// Calls on_row(statement) for each row.
template <class F>
cm::expected<void, Error> each_row(cm::expected<Statement, Error> statement, F&& on_row)
{
    if (!statement)
        return cm::unexpected(std::move(statement).error());
    while (true)
    {
        auto const row = statement->next();
        if (!row)
            return cm::unexpected(row.error());
        if (!*row)
            return {};
        on_row(std::as_const(*statement));
    }
}

} // namespace cm::store
