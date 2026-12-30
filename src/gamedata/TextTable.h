// SPDX-License-Identifier: MIT
// Our own tables of the game (data/*.txt): a line each for some versions, some races and some classes; # begins a remark.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/link/Expansion.h>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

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

} // namespace cm::gamedata::text
