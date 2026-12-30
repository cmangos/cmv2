// SPDX-License-Identifier: MIT
// What a character is by its race, its class and its level alone: its five attributes, its health and its mana before what
// they give, the experience of its level. Tables of ours (data/base_attributes.txt, base_pools.txt, experience.txt): the
// client does not say.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/link/Expansion.h>

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cm::gamedata
{

struct BaseStat
{
    std::array<std::uint16_t, 5> attributes{}; // strength, agility, stamina, intellect, spirit
    std::uint32_t health = 0;
    std::uint32_t mana = 0; // 0: its class has none

    friend bool operator==(BaseStat const&, BaseStat const&) = default;
};

// For one version of the game. The number of a line is right or the whole is refused; a number that was only worked out ("~"
// before it) counts as another.
class BaseStats
{
public:
    struct Texts
    {
        std::string_view attributes;
        std::string_view pools;
        std::string_view experience;
    };
    // The error says which of them, which line, and what is wrong with it; or which level lacks.
    [[nodiscard]] static cm::expected<BaseStats, std::string> parse(Texts const& texts, link::Expansion version);
    // The three files, in this folder.
    [[nodiscard]] static cm::expected<BaseStats, std::string> read(std::filesystem::path const& folder, link::Expansion version);

    // The same from rows; every level of every class that is there, or it is refused.
    struct Rows
    {
        struct Class
        {
            std::uint8_t id = 0;
            std::uint8_t level = 0;
            BaseStat stat;
        };
        std::vector<std::pair<std::uint8_t, std::uint32_t>> experience; // of a level
        std::vector<Class> classes;
        std::vector<std::pair<std::uint8_t, std::array<std::int16_t, 5>>> races;
    };
    [[nodiscard]] static cm::expected<BaseStats, std::string> of_rows(Rows const& rows, link::Expansion version);
    // Those of a class alone, and what a race adds to them.
    [[nodiscard]] std::optional<BaseStat> of_class(std::uint8_t class_id, std::uint8_t level) const noexcept;
    [[nodiscard]] std::optional<std::array<std::int16_t, 5>> of_race(std::uint8_t race) const noexcept;

    // None for a race or a class the version has not, or a level it has not. Whether the two go together, the client says.
    [[nodiscard]] std::optional<BaseStat> of(std::uint8_t race, std::uint8_t class_id, std::uint8_t level) const noexcept;
    // What it takes to leave this level: 0 for the last one, and those the version has not.
    [[nodiscard]] std::uint32_t experience(std::uint8_t level) const noexcept;

private:
    struct Race
    {
        bool known = false;
        std::array<std::int16_t, 5> more{};
    };
    struct Level
    {
        bool attributes_known = false;
        bool pools_known = false;
        BaseStat stat;
    };

    cm::expected<void, std::string> parse_attributes(std::string_view text, link::Expansion version);
    cm::expected<void, std::string> parse_pools(std::string_view text, link::Expansion version);
    cm::expected<void, std::string> parse_experience(std::string_view text, link::Expansion version);
    [[nodiscard]] cm::expected<void, std::string> check() const;

    std::uint8_t m_last_level = 0;
    std::array<Race, 32> m_races{};
    std::array<std::vector<Level>, 32> m_classes; // by level - 1; empty: the version has not the class
    std::vector<std::uint32_t> m_experience;      // by level - 1
};

} // namespace cm::gamedata
