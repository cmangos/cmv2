// SPDX-License-Identifier: MIT
#include "rules/Tables.h"

#include <algorithm>
#include <charconv>
#include <cmath>

namespace cm::rules
{

TableDef const* find_table(std::string_view name) noexcept
{
    for (auto const& one : tables)
        if (one.name == name)
            return &one;
    return nullptr;
}

std::string text_of(TableDef const& table, Key const& key)
{
    std::string out;
    for (std::size_t i = 0; i < table.keys.size(); ++i)
        out += (i == 0 ? "" : "/") + std::to_string(key.at(i));
    return out;
}

std::optional<Key> key_of(TableDef const& table, std::string_view text)
{
    Key out{};
    for (std::size_t i = 0; i < table.keys.size(); ++i)
    {
        auto const end = std::min(text.find('/'), text.size());
        auto const word = text.substr(0, end);
        auto const [last, error] = std::from_chars(word.data(), word.data() + word.size(), out.at(i));
        if (error != std::errc{} || last != word.data() + word.size() || out.at(i) < 0 || (end == text.size()) != (i + 1 == table.keys.size()))
            return std::nullopt;
        text.remove_prefix(std::min(end + 1, text.size()));
    }
    return out;
}

bool fits(ColumnDef const& column, double value) noexcept
{
    return value >= column.min && value <= column.max && (column.real || std::floor(value) == value);
}

bool fits(TableDef const& table, std::vector<double> const& values) noexcept
{
    return values.size() == table.values.size() && std::ranges::equal(table.values, values, [](ColumnDef const& column, double value) { return fits(column, value); });
}

} // namespace cm::rules
