// SPDX-License-Identifier: MIT
// The dungeons a 3.3.5a client offers in its dungeon finder, as its data give them: one by one, and the "random" ones, each of which
// stands for a group of them. The versions before have no such window.
#pragma once

#include <cm/bytes/Expected.h>

#include <bitset>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace cm::gamedata
{

inline constexpr std::size_t max_dungeons = 256;
using DungeonSet = std::bitset<max_dungeons>; // by their place in Dungeons::all()

class Dungeons
{
public:
    enum class Type : std::uint8_t
    {
        dungeon = 1,
        raid = 2,
        heroic = 5,
        random = 6,
    };
    // Why somebody may not go there: the client's own numbers, each has its text.
    enum class Lock : std::uint32_t
    {
        none = 0,
        level_too_low = 2,
        level_too_high = 3,
        out_of_season = 1031,
    };
    struct Dungeon
    {
        std::uint32_t id = 0;
        Type type = Type::dungeon;
        std::uint32_t map = 0;
        std::uint8_t difficulty = 0; // 0 normal, 1 heroic
        std::uint8_t min_level = 0;
        std::uint8_t max_level = 0;
        bool holiday = false;    // open for a holiday only
        std::uint32_t group = 0; // a random one stands for those of its group

        // As the client names it.
        [[nodiscard]] std::uint32_t slot() const noexcept { return static_cast<std::uint32_t>(type) << 24U | id; }
        [[nodiscard]] bool single() const noexcept { return type == Type::dungeon || type == Type::heroic; }
        friend bool operator==(Dungeon const&, Dungeon const&) = default;
    };

    // In the order of their numbers; those past max_dungeons are left out.
    explicit Dungeons(std::vector<Dungeon> dungeons);
    [[nodiscard]] static cm::expected<Dungeons, std::string> read(std::filesystem::path const& client_data);

    [[nodiscard]] std::vector<Dungeon> const& all() const noexcept { return m_all; }
    [[nodiscard]] std::optional<std::size_t> place(std::uint32_t id) const;
    // A slot of a client: nothing if there is no such dungeon, or it is of another type.
    [[nodiscard]] std::optional<std::size_t> place_of_slot(std::uint32_t slot) const;
    // Those a random one stands for; one that is not random: itself.
    [[nodiscard]] DungeonSet stands_for(std::size_t place) const;
    // No holiday is known of yet: none is in season.
    [[nodiscard]] static Lock lock(Dungeon const& dungeon, std::uint8_t level) noexcept;
    [[nodiscard]] DungeonSet open_to(std::uint8_t level) const;

private:
    std::vector<Dungeon> m_all;
};

} // namespace cm::gamedata
