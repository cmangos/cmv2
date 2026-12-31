// SPDX-License-Identifier: MIT
// The rows that travel (schema/character/, msg/gen/CharacterRows.h) and those of the tables: the same columns, under the same names.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/link/msg/StoreData.h>
#include <cm/store/Database.h>
#include <cm/store/Error.h>
#include <cm/store/Units.h>

#include <bit>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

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

// A 64-bit GUID is kept bit for bit: the databases have no unsigned number of that size.
template <class T>
Done bind_one(store::Statement& statement, int parameter, T const& value)
{
    if constexpr (std::is_same_v<T, std::uint64_t>)
        return statement.bind_value(parameter, std::bit_cast<std::int64_t>(value));
    else if constexpr (std::is_same_v<T, std::optional<std::uint64_t>>)
        return statement.bind_value(parameter, value.transform([](std::uint64_t it) { return std::bit_cast<std::int64_t>(it); }));
    else
        return statement.bind_value(parameter, value);
}

// Its values, in the order of columns_of(), from the parameter `first` on (the first of a statement is 1).
template <class Row>
Done bind(store::Statement& statement, int first, Row const& row)
{
    Done bound;
    row.visit([&](std::uint16_t column, auto const& value) {
        if (bound)
            bound = bind_one(statement, column + first, value);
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
    else if constexpr (std::is_same_v<T, std::string>)
        out = row.text(column);
    else if constexpr (std::is_same_v<T, std::vector<std::uint8_t>>)
    {
        auto const bytes = row.blob(column);
        out.assign(bytes.begin(), bytes.end());
    }
    else
        out = static_cast<T>(row.int64(column));
}

template <class Row>
void read(store::Statement const& row, Row& out)
{
    out.visit([&](std::uint16_t column, auto& value) { read_value(row, column, value); });
}

} // namespace cm::vault::rows
