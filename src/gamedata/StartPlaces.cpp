// SPDX-License-Identifier: MIT
#include "gamedata/StartPlaces.h"

#include <cm/paths/Paths.h>

#include <array>
#include <cmath>
#include <format>
#include <fstream>
#include <iterator>
#include <locale>
#include <sstream>

namespace cm::gamedata
{

namespace
{

constexpr std::uint32_t all_bits = 0xFFFFFFFF;
constexpr std::uintmax_t max_file = std::uintmax_t{1} << 20;

// "3", "1,4", "*"; `named`: a word is one of the versions of the game.
std::optional<std::uint32_t> set_of(std::string const& text, bool named)
{
    if (text == "*")
        return all_bits;
    std::uint32_t out = 0;
    std::istringstream words{text};
    for (std::string word; std::getline(words, word, ',');)
    {
        if (named)
        {
            auto const version = link::parse_expansion(word);
            if (!version)
                return std::nullopt;
            out |= 1U << static_cast<unsigned>(*version);
            continue;
        }
        if (word.empty() || word.size() > 2 || word.find_first_not_of("0123456789") != std::string::npos)
            return std::nullopt;
        auto const number = std::stoul(word);
        if (number < 1 || number > 31)
            return std::nullopt;
        out |= 1U << number;
    }
    return out == 0 ? std::nullopt : std::optional{out};
}

} // namespace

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
        words >> races >> classes >> level >> at.map >> at.zone >> at.x >> at.y >> at.z >> at.orientation;
        auto const of_versions = set_of(versions, true);
        auto const of_races = set_of(races, false);
        auto const of_classes = set_of(classes, false);
        if (!words || (words >> rest) || level < 1 || level > 80 || !of_versions || !of_races || !of_classes)
            return cm::unexpected(std::format("line {}: expected \"games races classes level map zone x y z direction\"", number));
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
    auto const shown = cm::paths::to_utf8(file);
    std::error_code error;
    if (auto const size = std::filesystem::file_size(file, error); error || size > max_file)
        return cm::unexpected(std::format("{}: {}", shown, error ? error.message() : "too large"));
    std::ifstream in{file, std::ios::binary};
    std::string const text{std::istreambuf_iterator<char>{in}, {}};
    if (!in)
        return cm::unexpected(shown + ": cannot be read");
    auto out = parse(text);
    if (!out)
        return cm::unexpected(std::format("{}, {}", shown, out.error()));
    return out;
}

std::optional<StartPlace> StartPlaces::of(link::Expansion version, std::uint8_t race, std::uint8_t class_id) const
{
    if (race > 31 || class_id > 31)
        return std::nullopt;
    for (auto const& line : m_lines)
        if (((line.versions >> static_cast<unsigned>(version)) & 1U) != 0 && ((line.races >> race) & 1U) != 0 && ((line.classes >> class_id) & 1U) != 0)
            return line.place;
    return std::nullopt;
}

} // namespace cm::gamedata
