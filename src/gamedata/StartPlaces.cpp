// SPDX-License-Identifier: MIT
#include "gamedata/StartPlaces.h"

#include "gamedata/TextTable.h"

#include <cmath>
#include <format>
#include <locale>
#include <sstream>

namespace cm::gamedata
{

cm::expected<StartPlaces, std::string> StartPlaces::parse(std::string_view text)
{
    StartPlaces out;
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
        Line one;
        auto& at = one.place;
        unsigned level = 0;
        words >> races >> classes >> level >> at.map >> at.zone >> at.x >> at.y >> at.z >> at.orientation >> at.home;
        auto const of_versions = text::set_of(versions, true);
        auto const of_races = text::set_of(races, false);
        auto const of_classes = text::set_of(classes, false);
        if (!words || (words >> rest) || level < 1 || level > 80 || !of_versions || !of_races || !of_classes)
            return cm::unexpected(std::format("line {}: expected \"games races classes level map zone x y z direction home\"", number));
        // The clients load the world there: a place outside of it would end them.
        constexpr float edge = 17066;
        if (!(std::abs(at.x) < edge) || !(std::abs(at.y) < edge) || !(std::abs(at.z) < edge) || !std::isfinite(at.orientation))
            return cm::unexpected(std::format("line {}: a place outside of the world", number));
        at.level = static_cast<std::uint8_t>(level);
        one.versions = *of_versions;
        one.races = *of_races;
        one.classes = *of_classes;
        out.m_lines.push_back(one);
    }
    return out;
}

cm::expected<StartPlaces, std::string> StartPlaces::read(std::filesystem::path const& file)
{
    return text::read<StartPlaces>(file);
}

void StartPlaces::add(link::Expansion version, std::uint8_t race, std::uint8_t class_id, StartPlace const& one)
{
    if (race < 32 && class_id < 32)
        m_lines.push_back({.versions = 1U << static_cast<unsigned>(version), .races = 1U << race, .classes = 1U << class_id, .place = one});
}

std::optional<StartPlace> StartPlaces::of(link::Expansion version, std::uint8_t race, std::uint8_t class_id) const
{
    for (auto const& line : m_lines)
        if (text::is_for(line, version, race, class_id))
            return line.place;
    return std::nullopt;
}

} // namespace cm::gamedata
