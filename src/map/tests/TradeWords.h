// SPDX-License-Identifier: MIT
// What TradeProgram.cpp writes down of a character, and TradeKillTests.cpp reads on the disk.
#pragma once

#include <cm/link/msg/gen/CharacterRows.h>

#include <algorithm>
#include <cstdint>
#include <format>
#include <istream>
#include <string>

namespace cm::map::test
{

inline constexpr std::int32_t trade_treasure = 1000; // alone in its place, enchanted, with a charge used
inline constexpr std::int32_t trade_herb = 1001;     // 20 a stack

inline constexpr char const* trade_cards = "1000\tA treasure\t\tstackable=1 max_durability=30\n1001\tA herb\t\tstackable=20\n";

// "7/23=1000x1+1900" for each item: its number, its slot, its entry, how many, its enchantment.
inline std::string words_of(link::msg::gen::CharacterRows const& rows)
{
    auto items = rows.item;
    std::ranges::sort(items, {}, &link::msg::gen::ItemRow::item_id);
    std::string out;
    for (auto const& one : items)
    {
        out += std::format("{}{}/{}={}x{}", out.empty() ? "" : ",", one.item_id, one.slot, one.entry, one.stack_count);
        for (auto const& of : rows.item_enchantment)
            if (of.item_id == one.item_id)
                out += std::format("+{}", of.enchantment_id);
        for (auto const& of : rows.item_spell_charge)
            if (of.item_id == one.item_id)
                out += std::format("*{}", of.charges);
    }
    return out.empty() ? "-" : out;
}

struct Word
{
    std::uint32_t character = 0;
    std::uint64_t epoch = 0;
    std::int64_t xp = 0; // how many exchanges it made
    std::int64_t money = 0;
    std::string items = "-";

    [[nodiscard]] std::string text() const { return std::format("{} {} {} {} {}", character, epoch, xp, money, items); }
    friend std::istream& operator>>(std::istream& in, Word& to) { return in >> to.character >> to.epoch >> to.xp >> to.money >> to.items; }
};

} // namespace cm::map::test
