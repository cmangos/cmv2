// SPDX-License-Identifier: MIT
// The rows of several characters, in few questions: a server far away is asked once for 64 of them, and not once for each.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/store/Database.h>
#include <cm/store/Error.h>
#include <cm/store/Units.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace cm::vault
{

// `before` ends with "... IN ", `after` comes behind the list. The parameter 1 is `realm`, the others are the characters. The rows are
// in the order of `after` within each question only.
template <class F>
cm::expected<void, store::Error> of_several(store::Database& db, std::string_view before, std::string_view after, std::int64_t realm,
    std::span<std::uint32_t const> characters, F const& on_row)
{
    constexpr std::size_t at_once = 64;
    std::string sql{before};
    for (std::size_t i = 0; i < at_once; ++i)
        sql += i == 0 ? "(?" : ", ?";
    sql += ")";
    sql += after;
    for (std::size_t done = 0; done < characters.size(); done += at_once)
    {
        auto statement = db.prepare(sql);
        if (!statement)
            return cm::unexpected(statement.error());
        auto bound = statement->bind_value(1, realm);
        for (std::size_t i = 0; bound && i < at_once; ++i) // nobody has the number 0
            bound = statement->bind_value(static_cast<int>(i) + 2, done + i < characters.size() ? std::int64_t{characters[done + i]} : 0);
        if (!bound)
            return bound;
        if (auto const read = store::each_row(std::move(statement), on_row); !read)
            return read;
    }
    return {};
}

} // namespace cm::vault
