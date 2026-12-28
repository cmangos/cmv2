// SPDX-License-Identifier: MIT
#include "extract/db/Tables.h"

#include "extract/db/tables/Fields.h"

#include <algorithm>

namespace cm::extract::db
{

std::span<const TableSpec> tables()
{
    static std::vector<TableSpec> const all = [] {
        std::vector<TableSpec> out;
        for (auto const theme : {spells(), characters(), creatures(), items(), world(), rules(), curves()})
            out.insert(out.end(), theme.begin(), theme.end());
        return out;
    }();
    return all;
}

bool TableSpec::has_texts() const noexcept
{
    return std::ranges::any_of(fields, [](Field const& f) { return f.kind == Kind::text; });
}

std::uint32_t TableSpec::declared_fields(link::Expansion expansion) const noexcept
{
    return (size[static_cast<std::size_t>(expansion)] + 3U * packed) / 4;
}

std::vector<Column> columns_of(TableSpec const& table, bool texts)
{
    std::vector<Column> out;
    for (auto const& f : table.fields)
    {
        if ((f.kind == Kind::text) != texts)
            continue;
        auto const count = *std::ranges::max_element(f.count);
        for (std::uint8_t i = 0; i < count; ++i)
        {
            Column column{std::string{f.name}, f.kind, {}, false};
            if (count > 1)
                column.name += "_" + std::to_string(i);
            for (std::size_t v = 0; v < column.at.size(); ++v)
            {
                bool const has = table.size[v] != none && f.at[v] != none && i < f.count[v];
                column.at[v] = has ? static_cast<std::uint16_t>(f.at[v] + i * (f.kind == Kind::byte ? 1 : 4)) : none;
                column.nullable = column.nullable || (!has && table.size[v] != none);
            }
            out.push_back(std::move(column));
        }
    }
    return out;
}

} // namespace cm::extract::db
