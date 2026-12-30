// SPDX-License-Identifier: MIT
#include "gamedata/StartStats.h"

#include "gamedata/TextTable.h"

#include <format>
#include <locale>
#include <sstream>

namespace cm::gamedata
{

cm::expected<StartStats, std::string> StartStats::parse(std::string_view text)
{
    constexpr std::uint32_t most = 1'000'000;
    StartStats out;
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
        std::string races;
        std::string classes;
        std::string rest;
        std::int64_t health = 0;
        std::int64_t mana = 0;
        std::int64_t next_level = 0;
        words >> races >> classes >> health >> mana >> next_level;
        auto const of_versions = text::set_of(versions, true);
        auto const of_races = text::set_of(races, false);
        auto const of_classes = text::set_of(classes, false);
        if (!words || (words >> rest) || !of_versions || !of_races || !of_classes || health < 1 || health > most || mana < 0 || mana > most ||
            next_level < 0 || next_level > most)
            return cm::unexpected(std::format("line {}: expected \"games races classes health mana experience\"", number));
        out.m_lines.push_back({*of_versions, *of_races, *of_classes,
            {static_cast<std::uint32_t>(health), static_cast<std::uint32_t>(mana), static_cast<std::uint32_t>(next_level)}});
    }
    return out;
}

cm::expected<StartStats, std::string> StartStats::read(std::filesystem::path const& file)
{
    return text::read<StartStats>(file);
}

void StartStats::add(link::Expansion version, std::uint8_t race, std::uint8_t class_id, StartStat const& one)
{
    if (race < 32 && class_id < 32)
        m_lines.push_back({.versions = 1U << static_cast<unsigned>(version), .races = 1U << race, .classes = 1U << class_id, .stat = one});
}

std::optional<StartStat> StartStats::of(link::Expansion version, std::uint8_t race, std::uint8_t class_id) const
{
    for (auto const& line : m_lines)
        if (text::is_for(line, version, race, class_id))
            return line.stat;
    return std::nullopt;
}

} // namespace cm::gamedata
