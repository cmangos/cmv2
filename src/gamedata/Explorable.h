// SPDX-License-Identifier: MIT
// The places one discovers: the zones and their parts, each with its bit among those a character knows. Two of them may have the same (1.12.1).
#pragma once

#include "gamedata/Description.h"

#include <cstdint>
#include <string_view>

namespace cm::gamedata
{

struct Explorable
{
    std::uint32_t id = 0;
    std::uint32_t bit = 0;
    std::int32_t level = 0; // 0: none, it gives no experience; below: known without going there
    std::string_view name{};

    static constexpr auto table()
    {
        return describe("dbc_area_table", column<&Explorable::bit>("AreaBit"), column<&Explorable::level>("ExplorationLevel"), column<&Explorable::name>("AreaName_lang"));
    }
};

} // namespace cm::gamedata
