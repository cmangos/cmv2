// SPDX-License-Identifier: MIT
// What a quest gives of experience and of money. It says neither: it has a level and two difficulties, from 1 to 8, and two tables of each version
// of the game have the amounts (rules/Tables.h: quest_experience, quest_money). A character counts by its level alone.
//
// Read on some 2,700 quests handed in and 3,100 descriptions of official servers of 2.x and 3.x: all but a few follow these rules. Of 1.12.1, only the
// descriptions are known.
//
// The program does not have these tables. What is not in them is unknown, and said so (nothing): it is never 0.
#pragma once

#include <cm/link/Expansion.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace cm::rewards
{

inline constexpr std::uint8_t quest_levels = 100;
inline constexpr std::uint8_t difficulties = 8;
inline constexpr std::uint32_t most_money = 0x7FFFFFFF; // the clients read it signed

class QuestTables // of one version
{
public:
    // Outside of the levels and the difficulties: not kept.
    void set_experience(std::uint8_t level, std::uint8_t difficulty, std::uint32_t amount) noexcept { set(m_experience, level, difficulty, amount); }
    void set_money(std::uint8_t level, std::uint8_t difficulty, std::uint32_t copper) noexcept { set(m_money, level, difficulty, copper); }

    // Of difficulty 0: 0, it gives none.
    [[nodiscard]] std::optional<std::uint32_t> experience(int level, std::uint8_t difficulty) const noexcept { return get(m_experience, level, difficulty); }
    [[nodiscard]] std::optional<std::uint32_t> money(int level, std::uint8_t difficulty) const noexcept { return get(m_money, level, difficulty); }

    friend bool operator==(QuestTables const&, QuestTables const&) = default;

private:
    using Amounts = std::array<std::optional<std::uint32_t>, std::size_t{quest_levels} * difficulties>;
    static void set(Amounts& in, int level, std::uint8_t difficulty, std::uint32_t amount) noexcept;
    [[nodiscard]] static std::optional<std::uint32_t> get(Amounts const& in, int level, std::uint8_t difficulty) noexcept;

    Amounts m_experience{};
    Amounts m_money{};
};

struct QuestWorth
{
    int level = 1; // -1: that of the character
    std::uint8_t experience_difficulty = 0; // 0: none
    std::uint8_t money_difficulty = 0;
};

// Of the original game, to a character who has levels to gain: less and less from six levels above the quest, a tenth from ten. What an object or
// an aura of the character adds comes after.
[[nodiscard]] std::optional<std::uint32_t> experience_of(QuestTables const& tables, QuestWorth const& quest, std::uint8_t level) noexcept;
// What it gives. What a quest asks for is its own, and is taken whatever it gives.
[[nodiscard]] std::optional<std::uint32_t> money_of(QuestTables const& tables, QuestWorth const& quest, std::uint8_t level) noexcept;
// The copper that comes for the experience, to who has no level to gain. The clients show it: the server tells them of it with the quest.
[[nodiscard]] std::optional<std::uint32_t> money_for_experience(link::Expansion version, QuestTables const& tables, QuestWorth const& quest, std::uint8_t level) noexcept;

struct QuestGift
{
    std::optional<std::uint32_t> experience; // nothing: unknown
    std::optional<std::uint32_t> money;

    friend bool operator==(QuestGift const&, QuestGift const&) = default;
};
// At the last level: no experience, and money for it. 2.4.3 gives it with the money of the quest, 3.3.5a the greater of the two. Which of them 1.12.1
// did is not known: the greater, that gives less.
[[nodiscard]] QuestGift gift_of(link::Expansion version, QuestTables const& tables, QuestWorth const& quest, std::uint8_t level, bool last_level) noexcept;

} // namespace cm::rewards
