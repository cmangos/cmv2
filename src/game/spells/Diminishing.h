// SPDX-License-Identifier: MIT
// What holds a unit (stunned, afraid, rooted...) holds it less and less when it comes back soon: whole, half, a quarter, then it is immune; from the
// start again 15 s after the end of the last. The spells that wear each other out so are of a group.
//
//   between players, or who they control: every group; and what holds one lasts 10 s at the most, since 2.4.3. On a creature: a few groups only
//   (wears_on_creatures()), and no limit.
//   that limit comes first, then what the target has to shorten such spells, then the group: a fear of 20 s is one of 7 for who shortens them by 30 %.
//
// Measured in 3.x: the shares, the limit, 15 s (never before; a few seconds more at times), most of the groups; in 2.x: the limit, the halves. Supposed:
// 1.12.1, and the groups of 2.4.3 but for those said below.
#pragma once

#include "gamedata/Spells.h"

#include <cm/link/Expansion.h>

#include <cstdint>
#include <optional>
#include <vector>

namespace cm::spells
{

enum class DiminishingGroup : std::uint8_t
{
    none,
    limited,       // it lasts no longer than the others between players, but never less
    stun,
    chance_stun,   // put by an aura or an item, by chance
    kidney_shot,   // before 3.3.5a
    ambush,        // 3.3.5a: Cheap Shot, Pounce
    fear,          // 2.4.3: Seduction too; 3.3.5a: Blind and the charms too
    warlock_fear,  // 1.12.1
    blind,         // 1.12.1; 2.4.3: Cyclone too
    cyclone,       // 3.3.5a
    incapacitated, // Gouge, Sap, Repentance; 2.4.3: Polymorph too; 3.3.5a: Freezing Trap, Wyvern Sting, Shackle Undead, Hex, Hungering Cold too
    polymorph,     // 1.12.1
    sleep,         // 3.3.5a: frozen too
    frozen,        // before 3.3.5a
    root,
    chance_root,
    charm,         // before 3.3.5a
    silence,       // not in 2.4.3
    disarm,
    horror,
    banish,
    scatter,       // Scatter Shot; 3.3.5a: Dragon's Breath too
    dragons_breath, // 2.4.3
    taunt,         // 3.3.5a
};

// `by_chance`: an aura or an item cast it, nobody chose to. A spell that puts no aura has none.
[[nodiscard]] DiminishingGroup diminishing_group(link::Expansion version, gamedata::Spell const& spell, bool by_chance) noexcept;
// Whether a group wears out on this target; `between_players`: caster and target are both players, or controlled by one.
[[nodiscard]] bool wears_out(link::Expansion version, DiminishingGroup group, bool between_players) noexcept;

// What the realm may want otherwise.
struct DiminishingTimes
{
    std::uint32_t forgotten_ms = 15000;
    std::uint32_t most_ms = 10000;
};

// How long at the most between players; nothing: no limit.
[[nodiscard]] std::optional<std::uint32_t> most_between_players(link::Expansion version, gamedata::Spell const& spell, DiminishingGroup group,
    DiminishingTimes const& times = {}) noexcept;

struct Lasting
{
    std::uint32_t ms = 0;          // as its caster would have it last; one without end is not to be asked
    std::uint8_t before = 0;       // Diminishing::before()
    bool between_players = false;
    float shortened = 0;           // percent, by what the target has (auras 232, 234, 246)
};
// How long it holds. 0 of a spell that had some: the target is immune, and it does not count.
[[nodiscard]] std::uint32_t held_ms(link::Expansion version, gamedata::Spell const& spell, DiminishingGroup group, Lasting const& hold,
    DiminishingTimes const& times = {}) noexcept;

// Those a unit had, by group. The times: any clock that only goes on, in ms.
class Diminishing
{
public:
    // How many of the group count at this moment. None is forgotten while one still holds.
    [[nodiscard]] std::uint8_t before(DiminishingGroup group, std::uint64_t now_ms, DiminishingTimes const& times = {}) const noexcept;
    // One holds from now on: only one that landed, and was not refused.
    void began(DiminishingGroup group, std::uint64_t now_ms, DiminishingTimes const& times = {});
    // It holds no more, for whatever reason.
    void ended(DiminishingGroup group, std::uint64_t now_ms) noexcept;
    // Forgets those that count no more.
    void clean(std::uint64_t now_ms, DiminishingTimes const& times = {}) noexcept;
    [[nodiscard]] bool empty() const noexcept { return m_groups.empty(); }

private:
    struct One
    {
        std::uint64_t since_ms = 0; // the end of the last
        DiminishingGroup group{};
        std::uint8_t count = 0;
        std::uint8_t holding = 0;
    };
    [[nodiscard]] static bool forgotten(One const& one, std::uint64_t now_ms, DiminishingTimes const& times) noexcept;

    std::vector<One> m_groups; // two or three
};

} // namespace cm::spells
