// SPDX-License-Identifier: MIT
#include "game/items/StartOutfit.h"

#include "game/items/Kinds.h"

#include <algorithm>

namespace cm::items
{

namespace
{

constexpr std::uint32_t eats = 11;          // the category of the spell of a food
constexpr std::uint32_t drinks = 59;
constexpr std::uint8_t death_knight = 6;

// As many as a vendor sells at once (arrows by 200), but a few only of what is eaten and drunk.
std::uint32_t count_of(link::Expansion version, std::uint8_t class_id, gamedata::ItemCard const& card)
{
    auto const& n = card.numbers;
    auto const count = std::max(card.buy_count, 1U);
    auto const category = n.spells[0].category; // 1.12.1 has no subclass for them
    if (n.item_class != item_class::consumable || (category != eats && category != drinks))
        return count;
    auto const stack = item_kind(card.entry, n).stack;
    if (version >= link::Expansion::wotlk)
        return std::min(stack, category == drinks ? 2U : class_id == death_knight ? 10U : 4U);
    auto const few = category == eats ? 4U : 2U;
    return stack > few ? few : count;
}

} // namespace

std::vector<Begins> start_outfit(
    link::Expansion version, std::uint8_t class_id, std::span<const gamedata::StartItem> items, gamedata::ItemCards const& cards)
{
    std::vector<Begins> bags;
    std::vector<Begins> out;
    for (auto const& item : items)
        if (auto const card = cards.find(item.item))
            (card->numbers.container_slots > 0 ? bags : out).push_back({item.item, count_of(version, class_id, *card)});
    out.insert(out.begin(), bags.begin(), bags.end());
    return out;
}

} // namespace cm::items
