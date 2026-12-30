// SPDX-License-Identifier: MIT
// The health and the mana a character has at the level it begins at: a table of ours (data/start_stats.txt), the client does not say.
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

struct StartStat
{
    std::uint32_t health = 1;
    std::uint32_t mana = 0;       // 0: its class has none
    std::uint32_t next_level = 0; // the experience it takes

    friend bool operator==(StartStat const&, StartStat const&) = default;
};

class StartStats
{
public:
    StartStats() = default;
    // The error says which line, and what is wrong with it.
    [[nodiscard]] static cm::expected<StartStats, std::string> parse(std::string_view text);
    [[nodiscard]] static cm::expected<StartStats, std::string> read(std::filesystem::path const& file);

    // One more, of one race and one class, below 32; those that came before it are looked at first.
    void add(link::Expansion version, std::uint8_t race, std::uint8_t class_id, StartStat const& one);
    [[nodiscard]] std::optional<StartStat> of(link::Expansion version, std::uint8_t race, std::uint8_t class_id) const;

private:
    struct Line
    {
        std::uint32_t versions = 0; // a bit each; all of them for *
        std::uint32_t races = 0;
        std::uint32_t classes = 0;
        StartStat stat;
    };
    std::vector<Line> m_lines;
};

} // namespace cm::gamedata
