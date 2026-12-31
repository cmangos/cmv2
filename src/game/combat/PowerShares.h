// SPDX-License-Identifier: MIT
// What the power of its caster adds to each effect of a spell: a share of the power of spells, a share of the attack power. The client of 3.3.5a says the
// first in its rows; nothing says the rest, nor any of it before: they are rules of the game (rules/Tables.h, spell_power), from data/power_shares.txt.
//
//   what an effect does = its amount + share of spells x power of spells x low_rank_kept() (Damage.h) + share of attack x attack power
//
// Of an aura that ticks, the share is that of one tick.
#pragma once

#include "gamedata/Spells.h"

#include <cm/bytes/Expected.h>
#include <cm/link/Expansion.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace cm::combat
{

inline constexpr std::size_t spell_effects = 3;
inline constexpr std::size_t most_points = 5; // of combo

class PowerShares // of one version of the game
{
public:
    struct Row
    {
        double spell = 0; // in 3.3.5a, 0: what the client's row says
        double attack = 0;
        std::array<double, most_points> with_points{}; // added to `attack`: with 1 combo point, with 2...
        double dice = 0;                               // for each point, what the dice may still add

        friend bool operator==(Row const&, Row const&) = default;
    };

    // `effect`: from 0 to 2; another is not kept.
    void set(std::uint32_t spell, std::size_t effect, Row const& row);
    [[nodiscard]] Row const* find(std::uint32_t spell, std::size_t effect) const noexcept;
    [[nodiscard]] bool empty() const noexcept { return m_rows.empty(); }
    [[nodiscard]] std::size_t size() const noexcept { return m_rows.size(); }
    // f(spell, effect, row), in no order.
    template <class F>
    void each(F const& f) const
    {
        for (auto const& [key, row] : m_rows)
            f(static_cast<std::uint32_t>(key / spell_effects), static_cast<std::size_t>(key % spell_effects), row);
    }

    friend bool operator==(PowerShares const&, PowerShares const&) = default;

private:
    std::unordered_map<std::uint64_t, Row> m_rows;
};

using AllPowerShares = std::array<PowerShares, link::expansion_count>;
[[nodiscard]] cm::expected<AllPowerShares, std::string> read_power_shares(std::string_view text); // the text of data/power_shares.txt

struct PowerShare
{
    double spell = 0;
    double attack = 0;
    double attack_most = 0; // above `attack` where the dice say between the two (one finishing move of 3.3.5a), else the same

    friend bool operator==(PowerShare const&, PowerShare const&) = default;
};
// `points`: the combo points it is cast with; above 5, 5. An effect that has no row gets nothing: 0. Unknown (nothing): there is no such effect, or
// nobody gave the table, before 3.3.5a: only then is usual_power_share() of any use.
[[nodiscard]] std::optional<PowerShare> power_share(
    link::Expansion version, PowerShares const& shares, gamedata::Spell const& spell, std::size_t effect, std::uint8_t points = 0) noexcept;

// Which attack power its share is of: the ranged one, for what a hunter does without a melee weapon, or the melee one.
[[nodiscard]] bool of_ranged_power(gamedata::Spell const& spell) noexcept;

} // namespace cm::combat
