// SPDX-License-Identifier: MIT
// What a new character has with it: the items the client gives to its race, its class and its sex (gamedata::start_items), and how many of
// each, which the client does not say.
#pragma once

#include "gamedata/CharacterRules.h"
#include "gamedata/ItemCards.h"

#include <cm/link/Expansion.h>

#include <cstdint>
#include <span>
#include <vector>

namespace cm::items
{

struct Begins
{
    std::uint32_t entry = 0;
    std::uint32_t count = 0;

    friend bool operator==(Begins const&, Begins const&) = default;
};

// The bags first: what goes in them then finds them. An item without a card is left out: nothing is known of it.
[[nodiscard]] std::vector<Begins> start_outfit(
    link::Expansion version, std::uint8_t class_id, std::span<const gamedata::StartItem> items, gamedata::ItemCards const& cards);

} // namespace cm::items
