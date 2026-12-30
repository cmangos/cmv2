// SPDX-License-Identifier: MIT
// Where a new character begins: a table of ours, tables/start_places.txt beside the program (data/ in the sources). The client has
// nothing of it. A line: games, races, classes (numbers separated by commas, or *), its level, then the map, the zone, x, y, z and the
// direction, and the area that its hearthstone names. The first line that fits is the one.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/link/Expansion.h>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cm::gamedata
{

struct StartPlace
{
    std::uint8_t level = 1;
    std::uint32_t map = 0;
    std::uint32_t zone = 0;
    float x = 0;
    float y = 0;
    float z = 0;
    float orientation = 0;
    std::uint32_t home = 0; // the area its hearthstone names

    friend bool operator==(StartPlace const&, StartPlace const&) = default;
};

class StartPlaces
{
public:
    StartPlaces() = default;
    // The error says which line, and what is wrong with it.
    [[nodiscard]] static cm::expected<StartPlaces, std::string> parse(std::string_view text);
    [[nodiscard]] static cm::expected<StartPlaces, std::string> read(std::filesystem::path const& file);

    // One more, of one race and one class, below 32; those that came before it are looked at first.
    void add(link::Expansion version, std::uint8_t race, std::uint8_t class_id, StartPlace const& one);
    [[nodiscard]] std::optional<StartPlace> of(link::Expansion version, std::uint8_t race, std::uint8_t class_id) const;
    [[nodiscard]] bool empty() const noexcept { return m_lines.empty(); }

private:
    struct Line
    {
        std::uint32_t versions = 0; // a bit each; all of them for *
        std::uint32_t races = 0;
        std::uint32_t classes = 0;
        StartPlace place;
    };
    std::vector<Line> m_lines;
};

} // namespace cm::gamedata
