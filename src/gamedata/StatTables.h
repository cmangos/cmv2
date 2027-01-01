// SPDX-License-Identifier: MIT
// What a point of agility, intellect, spirit or rating is worth, for a class at a level. Since 2.4.3 the client has it, in
// tables of a number a row (its "gt" tables); 1.12.1's has none: the formulas known of it are here, computed into the same
// numbers, so that the rules (game/stats) read one shape.
//
// Read once at the start, checked; nothing changes afterwards: any number of threads read it without a lock.
#pragma once

#include "gamedata/Avoidance.h"
#include "gamedata/ClientData.h"

#include <cm/bytes/Expected.h>
#include <cm/link/Expansion.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace cm::gamedata
{

// The client's classes run from 1 to 11 (6 since 3.x, 10 unused), its races to 11.
inline constexpr std::size_t class_count = 12;
inline constexpr std::size_t race_count = 12;

[[nodiscard]] std::uint8_t last_level(link::Expansion version) noexcept; // 60, 70 or 80

// The client's combat ratings, by its own index (the fields PLAYER_FIELD_COMBAT_RATING_1 + index). 1.12.1 has none,
// 2.4.3 the first 24, 3.3.5a all.
namespace rating
{
inline constexpr std::size_t weapon_skill = 0;
inline constexpr std::size_t defense = 1;
inline constexpr std::size_t dodge = 2;
inline constexpr std::size_t parry = 3;
inline constexpr std::size_t block = 4;
inline constexpr std::size_t hit_melee = 5;
inline constexpr std::size_t hit_ranged = 6;
inline constexpr std::size_t hit_spell = 7;
inline constexpr std::size_t crit_melee = 8;
inline constexpr std::size_t crit_ranged = 9;
inline constexpr std::size_t crit_spell = 10;
inline constexpr std::size_t hit_taken_melee = 11;
inline constexpr std::size_t hit_taken_ranged = 12;
inline constexpr std::size_t hit_taken_spell = 13;
inline constexpr std::size_t crit_taken_melee = 14;
inline constexpr std::size_t crit_taken_ranged = 15;
inline constexpr std::size_t crit_taken_spell = 16;
inline constexpr std::size_t haste_melee = 17;
inline constexpr std::size_t haste_ranged = 18;
inline constexpr std::size_t haste_spell = 19;
inline constexpr std::size_t weapon_skill_main = 20;
inline constexpr std::size_t weapon_skill_off = 21;
inline constexpr std::size_t weapon_skill_ranged = 22;
inline constexpr std::size_t expertise = 23;
inline constexpr std::size_t armor_penetration = 24;
inline constexpr std::size_t count = 25;
} // namespace rating

// What a class gets from its attributes and its ratings at a level. The chances are in percent.
struct ClassLevel
{
    double melee_crit_base = 0;
    double melee_crit = 0; // for a point of agility
    double dodge_base = 0;
    double dodge = 0; // for a point of agility
    // 3.3.5a: the dodge and the parry a character gets beyond its own agility are worth less and less: x of them make
    // 1 / (1 / most + slope / x).
    Avoidance avoidance; // not of the client: whoever plays by the rules of a realm puts it here
    double spell_crit_base = 0;
    double spell_crit = 0; // for a point of intellect
    // Health a second, standing out of combat, before any bonus.
    double health_regen_base = 0;
    double health_regen_low = 0;  // for each of the first 50 points of spirit
    double health_regen_high = 0; // for each point beyond
    // Mana a second, out of the five seconds after a spell: from the spirit (1.12.1), or for a point of spirit times
    // the square root of the intellect (since 2.x).
    double mana_regen_base = 0;
    double mana_regen = 0;
    std::array<double, rating::count> ratings{}; // the percents (or points of skill) of one point of rating

    friend bool operator==(ClassLevel const&, ClassLevel const&) = default;
};

// The client's own numbers for a class at a level, as its tables have them.
struct ClientRates
{
    double melee_crit_base = 0; // the chances: 1 is always
    double melee_crit = 0;
    double spell_crit_base = 0;
    double spell_crit = 0;
    double health_low = 0;
    double health_high = 0;
    double mana = 0;
    std::array<double, rating::count> ratings{}; // the points it takes for one percent; 0: this version has not this one
    std::array<double, rating::count> scalars{}; // 3.3.5a: what a class makes of it
};
// What they come to, since 2.4.3.
[[nodiscard]] ClassLevel class_level(link::Expansion version, std::uint8_t class_id, std::uint8_t level, ClientRates const& rates) noexcept;

class StatTables
{
public:
    // The client's, or for 1.12.1 the formulas. The error names the table and the row.
    [[nodiscard]] static cm::expected<StatTables, std::string> read(ClientData& client);
    // Without the client's data: whole in 1.12.1; since 2.4.3 nothing is known, and everything is worth 0. A character then
    // keeps its attributes, its health, its mana, its armour and its power, and shows no chance and gets nothing back.
    [[nodiscard]] static StatTables without_client(link::Expansion version);

    [[nodiscard]] link::Expansion version() const noexcept { return m_version; }
    [[nodiscard]] bool known() const noexcept { return m_known; } // false: without_client(), since 2.4.3
    [[nodiscard]] std::uint8_t max_level() const noexcept { return last_level(m_version); }
    // A level is brought within 1..max_level(); a class the client does not have gives nothing (all 0).
    [[nodiscard]] ClassLevel const& at(std::uint8_t class_id, std::uint8_t level) const noexcept;
    [[nodiscard]] std::size_t memory() const noexcept; // in bytes

private:
    explicit StatTables(link::Expansion version);

    void make_classic();
    [[nodiscard]] std::size_t index(std::size_t class_id, std::size_t level) const noexcept { return class_id * max_level() + level - 1; }

    link::Expansion m_version;
    bool m_known = false;
    std::vector<ClassLevel> m_levels; // [class][level - 1]
};

} // namespace cm::gamedata
