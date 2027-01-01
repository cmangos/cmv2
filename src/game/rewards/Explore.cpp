// SPDX-License-Identifier: MIT
#include "game/rewards/Explore.h"

#include "gamedata/TextTable.h"

#include <algorithm>
#include <cmath>
#include <istream>

namespace cm::rewards
{

cm::expected<std::array<ExploreTable, link::expansion_count>, std::string> read_explore_table(std::string_view text)
{
    return gamedata::text::read_lines<ExploreTable>(text, "games level experience", [](std::istream& words, std::uint32_t& worth) {
        if ((words >> std::ws).peek() == '~') // not seen: for who reads it
            words.get();
        words >> worth;
        return true;
    });
}

std::uint32_t experience_of_place(ExploreTable const& table, ExploreTerms const& terms, std::int32_t place_level, std::uint8_t level)
{
    if (place_level <= 0)
        return 0;
    double const gap = static_cast<double>(level) - place_level;
    auto const counts = gap < -terms.below ? level + terms.below : static_cast<double>(place_level);
    auto const after = table.upper_bound(static_cast<std::uint32_t>(counts));
    if (after == table.begin())
        return 0;
    auto const percent = gap > terms.above ? std::max(terms.least, 100 - (terms.loss * (gap - terms.above))) : 100;
    return static_cast<std::uint32_t>(std::floor(std::prev(after)->second * percent / 100));
}

} // namespace cm::rewards
