// SPDX-License-Identifier: MIT
// Our own tables of the game (data/*.txt): a line each for some versions, some races and some classes; # begins a remark.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/link/Expansion.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <locale>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>

namespace cm::gamedata::text
{

// "3", "1,4", "*", as bits; `named`: a word is one of the versions of the game.
[[nodiscard]] std::optional<std::uint32_t> set_of(std::string const& text, bool named);
inline constexpr std::uintmax_t max_file = 1024UL * 1024; // in bytes: those are small
// The whole file; the error names it.
[[nodiscard]] cm::expected<std::string, std::string> content(std::filesystem::path const& file, std::uintmax_t most = max_file);
[[nodiscard]] std::string shown(std::filesystem::path const& file);

template <class Table>
[[nodiscard]] cm::expected<Table, std::string> read(std::filesystem::path const& file)
{
    auto const all = content(file);
    if (!all)
        return cm::unexpected(all.error());
    auto out = Table::parse(*all);
    if (!out)
        return cm::unexpected(shown(file) + ", " + out.error());
    return out;
}

template <class Line>
[[nodiscard]] bool is_for(Line const& line, link::Expansion version, std::uint8_t race, std::uint8_t class_id)
{
    return race <= 31 && class_id <= 31 && ((line.versions >> static_cast<unsigned>(version)) & 1U) != 0 && ((line.races >> race) & 1U) != 0 &&
           ((line.classes >> class_id) & 1U) != 0;
}

// The lines of a text of ours: a set of versions, a number and what read_rest(words, one) takes of the rest: whether it is good. By version, then by number.
template <class Map, class ReadRest>
[[nodiscard]] cm::expected<std::array<Map, link::expansion_count>, std::string> read_lines(std::string_view all, std::string_view expected, ReadRest const& read_rest)
{
    std::array<Map, link::expansion_count> out;
    std::istringstream lines{std::string{all}};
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
        std::uint32_t key = 0;
        typename Map::mapped_type one;
        std::string rest;
        words >> key;
        bool const good = read_rest(words, one);
        auto const of_versions = set_of(versions, true);
        if (!words || (words >> rest) || !of_versions || key == 0 || !good)
            return cm::unexpected(std::format("line {}: expected \"{}\"", number, expected));
        for (std::size_t version = 0; version < out.size(); ++version)
            if ((*of_versions >> version & 1U) != 0 && !out.at(version).emplace(key, one).second)
                return cm::unexpected(std::format("line {}: {} is there already", number, key));
    }
    return out;
}

} // namespace cm::gamedata::text
