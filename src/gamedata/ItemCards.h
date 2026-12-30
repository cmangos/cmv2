// SPDX-License-Identifier: MIT
// The cards of the items: their names and their numbers, that the client does not have (it asks us for them, one by one). One question, find();
// whoever asks does not know where they come from.
//
// For now, from a file that whoever runs the server makes for itself, until the world's database holds them: none comes with the server. One
// for each version of the game, a line for an item, its parts between tabulations; # begins a line that is a remark:
//
//     25 <tab> Worn Shortsword <tab> what is written under it <tab> item_class=2 item_subclass=7 damage_min_1=1 damage_max_1=3
//
// The names of the numbers are those of client::ItemNumbers, with their place, from 1, when there are several (ItemCards.cpp); what is not said
// is as in there. Beside them, buy_count: how many are sold at once.
#pragma once

#include "game/client/packets/Items.h"

#include <cm/bytes/Expected.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cm::gamedata
{

struct ItemCard : client::ItemCard // its texts live as long as the ItemCards
{
    std::uint32_t buy_count = 1;
};

class ItemCards
{
public:
    [[nodiscard]] static cm::expected<ItemCards, std::string> parse(std::string_view text);
    [[nodiscard]] static cm::expected<ItemCards, std::string> read(std::filesystem::path const& file);

    [[nodiscard]] std::optional<ItemCard> find(std::uint32_t entry) const;
    [[nodiscard]] std::size_t size() const noexcept { return m_rows.size(); }
    [[nodiscard]] std::size_t memory() const noexcept; // in bytes

private:
    struct Text
    {
        std::uint32_t first = 0;
        std::uint32_t size = 0;
    };
    struct Row
    {
        std::uint32_t entry = 0;
        std::uint32_t words = 0;
        std::uint32_t buy_count = 1;
        Text name;
        Text description;
    };
    std::vector<Row> m_rows;            // by entry
    std::vector<std::uint32_t> m_words; // of each: which of its numbers are said, a bit each, then those
    std::string m_texts;
};

} // namespace cm::gamedata
