// SPDX-License-Identifier: MIT
// What the action bar of a new character begins with: a table of ours, tables/start_bars.txt beside the program (data/ in the sources). A
// line: games, races, classes (numbers separated by commas, or *), then its buttons: 0:6603 a spell, 83:item117 an item. The first line that
// fits is the one.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/link/Expansion.h>

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cm::gamedata
{

struct StartButton
{
    std::uint8_t button = 0;
    bool item = false; // else a spell
    std::uint32_t action = 0;

    friend bool operator==(StartButton const&, StartButton const&) = default;
};

class StartBars
{
public:
    StartBars() = default;
    // The error says which line, and what is wrong with it.
    [[nodiscard]] static cm::expected<StartBars, std::string> parse(std::string_view text);
    [[nodiscard]] static cm::expected<StartBars, std::string> read(std::filesystem::path const& file);

    // One more button of one race and one class, below 32. Those of a bar come one after the other.
    void add(link::Expansion version, std::uint8_t race, std::uint8_t class_id, StartButton const& one);
    [[nodiscard]] std::span<StartButton const> of(link::Expansion version, std::uint8_t race, std::uint8_t class_id) const; // empty: none is known

private:
    struct Line
    {
        std::uint32_t versions = 0; // a bit each; all of them for *
        std::uint32_t races = 0;
        std::uint32_t classes = 0;
        std::vector<StartButton> buttons;
    };
    std::vector<Line> m_lines;
};

} // namespace cm::gamedata
