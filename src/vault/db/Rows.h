// SPDX-License-Identifier: MIT
// The rows that travel (schema/character/, msg/gen/CharacterRows.h) and those of the tables: the same columns, under the same names.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/link/msg/StoreData.h>
#include <cm/store/Database.h>
#include <cm/store/Error.h>
#include <cm/store/Units.h>

#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <type_traits>

namespace cm::vault::rows
{

namespace gen = link::msg::gen;
using Done = cm::expected<void, store::Error>;

// "a, b, c"; `each`: how one is written, "{}" its name ("i.{}", "{} = ?").
[[nodiscard]] inline std::string columns_of(gen::RowDomain const& domain, std::string_view each = "{}")
{
    std::string out;
    for (auto const& column : domain.columns)
        out += (out.empty() ? "" : ", ") + std::vformat(each, std::make_format_args(column.name));
    return out;
}

// Its values, in the order of columns_of(), from the parameter `first` on (the first of a statement is 1).
template <class Row>
Done bind(store::Statement& statement, int first, Row const& row)
{
    Done bound;
    row.visit([&](std::uint16_t column, auto const& value) {
        if (bound)
            bound = statement.bind_value(column + first, value);
    });
    return bound;
}

template <class T>
void read_value(store::Statement const& row, int column, T& out)
{
    if constexpr (gen::wire::is_optional<T>)
    {
        if (row.is_null(column))
            out.reset();
        else
            read_value(row, column, out.emplace());
    }
    else if constexpr (std::is_same_v<T, double>)
        out = row.real(column);
    else
        out = static_cast<T>(row.int64(column));
}

template <class Row>
void read(store::Statement const& row, Row& out)
{
    out.visit([&](std::uint16_t column, auto& value) { read_value(row, column, value); });
}

} // namespace cm::vault::rows
