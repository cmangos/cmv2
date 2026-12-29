// SPDX-License-Identifier: MIT
#include "gamedata/TextTable.h"

#include <cm/paths/Paths.h>

#include <format>
#include <fstream>
#include <iterator>
#include <sstream>

namespace cm::gamedata::text
{

namespace
{

constexpr std::uint32_t all_bits = 0xFFFFFFFF;
constexpr std::uintmax_t max_file = std::uintmax_t{1} << 20;

} // namespace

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

std::string shown(std::filesystem::path const& file)
{
    return cm::paths::to_utf8(file);
}

cm::expected<std::string, std::string> content(std::filesystem::path const& file)
{
    std::error_code error;
    if (auto const size = std::filesystem::file_size(file, error); error || size > max_file)
        return cm::unexpected(std::format("{}: {}", shown(file), error ? error.message() : "too large"));
    std::ifstream in{file, std::ios::binary};
    std::string text{std::istreambuf_iterator<char>{in}, {}};
    if (!in)
        return cm::unexpected(shown(file) + ": cannot be read");
    return text;
}

} // namespace cm::gamedata::text
