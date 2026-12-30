// SPDX-License-Identifier: MIT
// What the game's data say of a new character: whether it may be, and where it begins. The client's own data (client.db), one read
// for each version of the game, and the table of the places (StartPlaces.h). Without them nobody creates a character; the rest
// works.
#pragma once

#include "game/client/packets/CharCreate.h"
#include "gamedata/CharacterRules.h"
#include "gamedata/StartPlaces.h"
#include "rules/Game.h"

#include <cm/bytes/Expected.h>
#include <cm/link/msg/StoreData.h>

#include <array>
#include <filesystem>
#include <memory>
#include <optional>
#include <utility>
#include <string>
#include <vector>

namespace cm::relay
{

class Creation
{
public:
    struct Start
    {
        std::uint8_t level = 1;
        link::msg::Position place;
    };

    // Slow: the whole of it is read. Never fails: what lacks is said by why_not().
    [[nodiscard]] static std::shared_ptr<Creation> read(std::filesystem::path const& client_data);

    // Of data that are in memory already, each of a version.
    [[nodiscard]] static std::shared_ptr<Creation const> of(std::vector<gamedata::CharacterData> data, gamedata::StartPlaces places);
    // What is changed of the original rules: where they begin is among them.
    void set_rules(std::vector<rules::Change> changes) { m_changes = std::move(changes); }

    // Empty: characters of this version can be created. Else why not, and what to type.
    [[nodiscard]] std::string const& why_not(link::Expansion version) const noexcept;
    [[nodiscard]] bool complete() const noexcept;

    // Where it begins, or what its client is told. `expansion`: what the account may play.
    [[nodiscard]] cm::expected<Start, client::ResponseCode> check(
        link::Expansion version, client::CharCreate const& wanted, link::Expansion expansion, std::int64_t realm = 0) const;
    // What it wears at first, by slot, for the list.
    [[nodiscard]] std::vector<link::msg::OutfitSlot> outfit(
        link::Expansion version, std::uint8_t race, std::uint8_t class_id, std::uint8_t gender) const;

private:
    struct Game
    {
        gamedata::CharacterData data;
        std::string why_not = "not read yet";
    };
    std::array<Game, link::expansion_count> m_games;
    std::optional<gamedata::StartPlaces> m_places; // a test's; else those of the rules
    std::vector<rules::Change> m_changes;
};

} // namespace cm::relay
