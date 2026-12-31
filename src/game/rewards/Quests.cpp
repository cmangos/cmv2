// SPDX-License-Identifier: MIT
#include "game/rewards/Quests.h"

#include "gamedata/StatTables.h"

#include <algorithm>

namespace cm::rewards
{

namespace
{

using Wide = std::uint64_t;

constexpr Wide to_nearest(Wide value, Wide step) noexcept
{
    return (value + step / 2) / step * step;
}

int level_of(QuestWorth const& quest, std::uint8_t of_character) noexcept
{
    return quest.level == -1 ? of_character : quest.level;
}

// In tenths.
Wide share_of(int levels_above) noexcept
{
    if (levels_above <= 5)
        return 10;
    return levels_above >= 10 ? 1 : static_cast<Wide>(20 - 2 * levels_above);
}

Wide round_experience(Wide value) noexcept
{
    return to_nearest(value, value > 1000 ? 50 : value > 500 ? 25 : value > 100 ? 10 : 5);
}

Wide round_replaced(Wide value) noexcept
{
    if (value < 1000)
        return (value + 24) / 50 * 50; // a half goes down there, and up everywhere else: so official servers told it
    return to_nearest(value, value >= 10'000 ? 500 : value >= 5000 ? 250 : 100);
}

} // namespace

void QuestTables::set(Amounts& in, int level, std::uint8_t difficulty, std::uint32_t amount) noexcept
{
    if (level >= 1 && level <= quest_levels && difficulty >= 1 && difficulty <= difficulties)
        in[(static_cast<std::size_t>(level) - 1) * difficulties + difficulty - 1] = amount;
}

std::optional<std::uint32_t> QuestTables::get(Amounts const& in, int level, std::uint8_t difficulty) noexcept
{
    if (difficulty == 0)
        return 0;
    if (level < 1 || level > quest_levels || difficulty > difficulties)
        return std::nullopt;
    return in[(static_cast<std::size_t>(level) - 1) * difficulties + difficulty - 1];
}

std::optional<std::uint32_t> experience_of(QuestTables const& tables, QuestWorth const& quest, std::uint8_t level) noexcept
{
    auto const its_level = level_of(quest, level);
    auto const whole = tables.experience(its_level, quest.experience_difficulty);
    if (!whole)
        return std::nullopt;
    return static_cast<std::uint32_t>(round_experience(Wide{*whole} * share_of(level - its_level) / 10));
}

std::optional<std::uint32_t> money_of(QuestTables const& tables, QuestWorth const& quest, std::uint8_t level) noexcept
{
    return tables.money(level_of(quest, level), quest.money_difficulty);
}

std::optional<std::uint32_t> money_for_experience(link::Expansion version, QuestTables const& tables, QuestWorth const& quest, std::uint8_t level) noexcept
{
    auto const its_level = level_of(quest, level);
    auto const whole = tables.experience(its_level, quest.experience_difficulty);
    if (!whole)
        return std::nullopt;
    // Six tenths of a copper for a point; twice to ten times as much for the quests of the last ten levels.
    auto const times = std::clamp(2 * (its_level - (gamedata::last_level(version) - 10)), 1, 10);
    return static_cast<std::uint32_t>(std::min<Wide>(round_replaced(Wide{*whole} * static_cast<Wide>(times)) * 3 / 5, most_money));
}

QuestGift gift_of(link::Expansion version, QuestTables const& tables, QuestWorth const& quest, std::uint8_t level, bool last_level) noexcept
{
    auto const money = money_of(tables, quest, level);
    if (!last_level)
        return {.experience = experience_of(tables, quest, level), .money = money};
    auto const instead = money_for_experience(version, tables, quest, level);
    if (!money || !instead)
        return {.experience = 0, .money = std::nullopt};
    if (version == link::Expansion::tbc)
        return {.experience = 0, .money = static_cast<std::uint32_t>(std::min<Wide>(Wide{*money} + *instead, most_money))};
    return {.experience = 0, .money = std::max(*money, *instead)};
}

} // namespace cm::rewards
