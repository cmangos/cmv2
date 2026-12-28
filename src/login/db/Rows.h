// SPDX-License-Identifier: MIT
// Reading the rows of a query, one by one.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/store/Database.h>
#include <cm/store/Error.h>

#include <utility>

namespace cm::login::db
{

// Calls on_row(statement) for each row.
template <class F>
cm::expected<void, store::Error> each_row(cm::expected<store::Statement, store::Error> statement, F&& on_row)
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

} // namespace cm::login::db
