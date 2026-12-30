// SPDX-License-Identifier: MIT
#include "gamedata/StartBars.h"

#include "gamedata/TextTable.h"

#include <algorithm>
#include <charconv>
#include <format>
#include <optional>
#include <sstream>

namespace cm::gamedata
{
namespace
{

template <class T>
std::optional<T> number(std::string_view text)
{
    T value{};
    auto const [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size())
        return std::nullopt;
    return value;
}

std::optional<StartButton> button_of(std::string_view word)
{
    constexpr std::uint8_t buttons = 120; // of the smallest bar, that of 1.12.1
    constexpr std::uint32_t most = 0xFFFFFF; // three bytes in the packet
    constexpr std::string_view item = "item";
    auto const sign = word.find(':');
    if (sign == std::string_view::npos)
        return std::nullopt;
    auto what = word.substr(sign + 1);
    bool const is_item = what.starts_with(item);
    if (is_item)
        what.remove_prefix(item.size());
    auto const button = number<std::uint8_t>(word.substr(0, sign));
    auto const action = number<std::uint32_t>(what);
    if (!button || *button >= buttons || !action || *action == 0 || *action > most)
        return std::nullopt;
    return StartButton{.button = *button, .item = is_item, .action = *action};
}

} // namespace

cm::expected<StartBars, std::string> StartBars::parse(std::string_view text)
{
    StartBars out;
    std::istringstream lines{std::string{text}};
    std::size_t line_number = 0;
    for (std::string line; std::getline(lines, line);)
    {
        ++line_number;
        line.resize(std::min(line.find('#'), line.size()));
        std::istringstream words{line};
        std::string versions;
        if (!(words >> versions))
            continue;
        std::string races;
        std::string classes;
        words >> races >> classes;
        auto const of_versions = text::set_of(versions, true);
        auto const of_races = text::set_of(races, false);
        auto const of_classes = text::set_of(classes, false);
        if (!words || !of_versions || !of_races || !of_classes)
            return cm::unexpected(std::format("line {}: expected \"games races classes button:spell button:itemnumber...\"", line_number));
        Line one{.versions = *of_versions, .races = *of_races, .classes = *of_classes, .buttons = {}};
        for (std::string word; words >> word;)
        {
            auto const button = button_of(word);
            if (!button || std::ranges::contains(one.buttons, button->button, &StartButton::button))
                return cm::unexpected(std::format("line {}: \"{}\" is not a button and its spell or its item, or is there twice", line_number, word));
            one.buttons.push_back(*button);
        }
        out.m_lines.push_back(std::move(one));
    }
    return out;
}

cm::expected<StartBars, std::string> StartBars::read(std::filesystem::path const& file)
{
    return text::read<StartBars>(file);
}

void StartBars::add(link::Expansion version, std::uint8_t race, std::uint8_t class_id, StartButton const& one)
{
    if (race >= 32 || class_id >= 32)
        return;
    Line line{.versions = 1U << static_cast<unsigned>(version), .races = 1U << race, .classes = 1U << class_id, .buttons = {one}};
    if (!m_lines.empty() && m_lines.back().versions == line.versions && m_lines.back().races == line.races && m_lines.back().classes == line.classes)
        m_lines.back().buttons.push_back(one);
    else
        m_lines.push_back(std::move(line));
}

std::span<StartButton const> StartBars::of(link::Expansion version, std::uint8_t race, std::uint8_t class_id) const
{
    for (auto const& line : m_lines)
        if (text::is_for(line, version, race, class_id))
            return line.buttons;
    return {};
}

} // namespace cm::gamedata
