// SPDX-License-Identifier: MIT
// To find a row of a table by its name, as somebody types it.
#pragma once

#include "gamedata/Table.h"

#include <cm/link/Text.h>

#include <string_view>
#include <vector>

namespace cm::gamedata
{

// Those of this name; when there are none, those whose name has it. Capitals or not.
template <class Row>
[[nodiscard]] std::vector<Row const*> named(Table<Row> const& table, std::string_view text)
{
    auto const wanted = link::fold_case(text);
    std::vector<Row const*> same;
    std::vector<Row const*> like;
    if (wanted.empty())
        return same;
    for (auto const& row : table.rows())
    {
        auto const name = link::fold_case(row.name);
        if (name == wanted)
            same.push_back(&row);
        else if (name.contains(wanted))
            like.push_back(&row);
    }
    return same.empty() ? like : same;
}

} // namespace cm::gamedata
