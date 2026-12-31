// SPDX-License-Identifier: MIT
#include "rules/Climates.h"

#include "gamedata/TextTable.h"

#include <algorithm>
#include <format>
#include <locale>
#include <sstream>

namespace cm::rules
{

cm::expected<AllClimates, std::string> read_climates(std::string_view text)
{
    AllClimates out;
    std::istringstream lines{std::string{text}};
    std::size_t number = 0;
    for (std::string line; std::getline(lines, line);)
    {
        ++number;
        line.resize(std::min(line.find('#'), line.size()));
        std::istringstream words{line};
        words.imbue(std::locale::classic());
        std::string versions;
        if (!(words >> versions))
            continue;
        std::uint32_t area = 0;
        std::string rest;
        Climate one;
        words >> area >> one.state;
        for (auto& chance : one.chances)
            words >> chance;
        auto const of_versions = gamedata::text::set_of(versions, true);
        if (!words || (words >> rest) || !of_versions || area == 0 || std::ranges::any_of(one.chances, [](double chance) { return !(chance >= 0 && chance <= 100); }))
            return cm::unexpected(std::format("line {}: expected \"game area kind spring summer autumn winter\"", number));
        for (std::size_t version = 0; version < out.size(); ++version)
            if ((*of_versions >> version & 1U) != 0 && !out.at(version).emplace(area, one).second)
                return cm::unexpected(std::format("line {}: the area {} is there already", number, area));
    }
    return out;
}

} // namespace cm::rules
