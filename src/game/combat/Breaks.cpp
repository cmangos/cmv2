// SPDX-License-Identifier: MIT
#include "game/combat/Breaks.h"

#include "gamedata/TextTable.h"

#include <cmath>
#include <istream>
#include <iterator>

namespace cm::combat
{

cm::expected<std::array<BreakTable, link::expansion_count>, std::string> read_break_table(std::string_view text)
{
    return gamedata::text::read_lines<BreakTable>(text, "games level damage", [](std::istream& words, std::uint32_t& damage) {
        words >> damage;
        return true;
    });
}

double damage_borne(BreakTable const& table, std::uint8_t level)
{
    if (table.empty())
        return 0;
    auto const above = table.lower_bound(level);
    if (above == table.begin())
        return above->second;
    auto const below = std::prev(above);
    if (above == table.end())
        return below->second;
    return std::lerp(static_cast<double>(below->second), static_cast<double>(above->second), static_cast<double>(level - below->first) / (above->first - below->first));
}

} // namespace cm::combat
