// SPDX-License-Identifier: MIT
#include "relay/Creation.h"

#include <algorithm>
#include <optional>
#include <utility>

namespace cm::relay
{

using client::ResponseCode;

namespace
{

// Where the client shows what is worn, by the kind of the item.
std::optional<std::uint8_t> slot_of(std::uint8_t inventory_type) noexcept
{
    switch (inventory_type)
    {
    case 1: return 0;   // head
    case 2: return 1;   // neck
    case 3: return 2;   // shoulders
    case 4: return 3;   // shirt
    case 5:
    case 20: return 4;  // chest, robe
    case 6: return 5;   // waist
    case 7: return 6;   // legs
    case 8: return 7;   // feet
    case 9: return 8;   // wrists
    case 10: return 9;  // hands
    case 16: return 14; // back
    case 13:
    case 17:
    case 21: return 15; // the main hand
    case 14:
    case 22:
    case 23: return 16; // the other
    case 15:
    case 25:
    case 26:
    case 28: return 17; // a bow, a thrown weapon, a gun, a relic
    case 19: return 18; // tabard
    default: return std::nullopt;
    }
}

} // namespace

std::shared_ptr<Creation const> Creation::read(std::filesystem::path const& client_data, std::filesystem::path const& start_places)
{
    auto out = std::make_shared<Creation>();
    auto places = gamedata::StartPlaces::read(start_places);
    for (auto const version : {link::Expansion::classic, link::Expansion::tbc, link::Expansion::wotlk})
    {
        auto& game = out->m_games.at(static_cast<std::size_t>(version));
        auto client = gamedata::ClientData::open(client_data, version);
        if (!client)
        {
            game.why_not = client.error();
            continue;
        }
        auto data = gamedata::CharacterData::read(*client);
        if (!data)
        {
            game.why_not = data.error();
            continue;
        }
        game.data = std::move(*data);
        game.why_not = places ? std::string{} : "where the characters begin: " + places.error();
    }
    if (places)
        out->m_places = std::move(*places);
    return out;
}

std::shared_ptr<Creation const> Creation::of(std::vector<gamedata::CharacterData> data, gamedata::StartPlaces places)
{
    auto out = std::make_shared<Creation>();
    for (auto& one : data)
    {
        auto& game = out->m_games.at(static_cast<std::size_t>(one.version));
        game.data = std::move(one);
        game.why_not.clear();
    }
    out->m_places = std::move(places);
    return out;
}

std::string const& Creation::why_not(link::Expansion version) const noexcept
{
    return m_games.at(static_cast<std::size_t>(version)).why_not;
}

bool Creation::complete() const noexcept
{
    return std::ranges::all_of(m_games, [](Game const& game) { return game.why_not.empty(); });
}

cm::expected<Creation::Start, ResponseCode> Creation::check(
    link::Expansion version, client::CharCreate const& wanted, link::Expansion expansion) const
{
    auto const& game = m_games.at(static_cast<std::size_t>(version));
    if (!game.why_not.empty())
        return cm::unexpected(ResponseCode::CHAR_CREATE_DISABLED);
    auto const& data = game.data;
    if (wanted.gender > 1 || !gamedata::go_together(data, wanted.race, wanted.class_id))
        return cm::unexpected(ResponseCode::CHAR_CREATE_FAILED);
    if (gamedata::expansion_needed(data, wanted.race, wanted.class_id) > static_cast<std::uint32_t>(expansion) && version > link::Expansion::classic)
        return cm::unexpected(ResponseCode::CHAR_CREATE_EXPANSION);
    gamedata::Appearance const looks{wanted.skin, wanted.face, wanted.hair_style, wanted.hair_colour, wanted.facial_hair};
    if (!gamedata::looks_allowed(data, wanted.race, wanted.class_id, wanted.gender, looks))
        return cm::unexpected(ResponseCode::CHAR_CREATE_FAILED);
    auto const place = m_places.of(version, wanted.race, wanted.class_id);
    if (!place)
        return cm::unexpected(ResponseCode::CHAR_CREATE_DISABLED);
    return Start{.level = place->level, .place = {.map = place->map, .instance = 0, .zone = place->zone, .x = place->x, .y = place->y, .z = place->z,
                                            .orientation = place->orientation}};
}

std::vector<link::msg::OutfitSlot> Creation::outfit(link::Expansion version, std::uint8_t race, std::uint8_t class_id, std::uint8_t gender) const
{
    std::vector<link::msg::OutfitSlot> out;
    auto const& game = m_games.at(static_cast<std::size_t>(version));
    if (!game.why_not.empty())
        return out;
    for (auto const& item : gamedata::start_items(game.data, race, class_id, gender))
        if (auto const slot = slot_of(item.inventory_type); slot && item.display != 0 && std::ranges::find(out, *slot, &link::msg::OutfitSlot::slot) == out.end())
            out.push_back({.slot = *slot, .display = item.display, .inventory_type = item.inventory_type, .enchant_visual = 0});
    return out;
}

} // namespace cm::relay
