// SPDX-License-Identifier: MIT
// What the worlds know of the game: for each version, the races, the emotes, the places, the skills and the spells from the client's data; and
// the tables of ours (StartStats.h, StartPlaces.h, BaseStats.h). Without the client's data, the races of the game and its continents are known
// all the same; the emotes have no animation, the places no name, and nobody casts anything.
#pragma once

#include "gamedata/BaseStats.h"
#include "gamedata/GameChannels.h"
#include "gamedata/ItemBonuses.h"
#include "gamedata/Places.h"
#include "gamedata/SpellTables.h"
#include "gamedata/StartPlaces.h"
#include "gamedata/StartSkills.h"
#include "gamedata/StartStats.h"
#include "gamedata/StatTables.h"

#include <cm/link/Expansion.h>
#include <cm/link/msg/Realm.h>

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace cm::map
{

struct Race
{
    std::array<std::uint32_t, 2> display{}; // male, female
    std::uint32_t faction = 0;              // of FactionTemplate
    link::Faction side = link::Faction::alliance;
};

struct TextEmote
{
    std::uint32_t emote = 0; // its animation; 0: none
    bool lasts = false;      // until its player moves
};

// The skills and the spells of the client.
struct Magic
{
    gamedata::SkillData skills;
    gamedata::SpellData spells;
};
// What makes the characteristics.
struct Growth
{
    gamedata::BaseStats base;
    gamedata::StatTables rates; // without the client's data, since 2.4.3: no chance, nothing that comes back
    std::optional<gamedata::ItemBonuses> items{}; // the enchantments, the sets; nothing: likewise
};

class Tables
{
public:
    // The other tables of ours are beside `start_stats`.
    [[nodiscard]] static std::shared_ptr<Tables const> read(std::filesystem::path const& client_data, std::filesystem::path const& start_stats);
    // Without any file: the races, and what a test gives.
    explicit Tables(gamedata::StartStats stats = {});

    [[nodiscard]] std::optional<Race> race(link::Expansion version, std::uint8_t race) const;
    [[nodiscard]] TextEmote emote(link::Expansion version, std::uint32_t text_emote) const;
    // False only when the client's are known, and it is none of them: the others' clients are not told of it.
    [[nodiscard]] bool may_be_an_emote(link::Expansion version, std::uint32_t text_emote) const;
    void set_emote(link::Expansion version, std::uint32_t text_emote, TextEmote emote);
    // For the social service; nothing: the client's data are not there.
    [[nodiscard]] std::optional<gamedata::GameChannels> const& channels(link::Expansion version) const;
    void set_channels(link::Expansion version, gamedata::GameChannels channels);
    // Its maps; without the client's data, the continents alone.
    [[nodiscard]] gamedata::Places const& places(link::Expansion version) const { return *m_games.at(static_cast<std::size_t>(version)).places; }
    void set_places(link::Expansion version, gamedata::Places places);
    [[nodiscard]] gamedata::StartStats const& stats() const noexcept { return m_stats; }
    // Null: the client's data are not there.
    [[nodiscard]] Magic const* magic(link::Expansion version) const noexcept;
    void set_magic(link::Expansion version, Magic magic);
    // Null: our tables are not there; a character then has what it begins with, whatever its level.
    [[nodiscard]] Growth const* growth(link::Expansion version) const noexcept;
    void set_growth(link::Expansion version, Growth growth);
    [[nodiscard]] gamedata::StartPlaces const& start_places() const noexcept { return m_start_places; }
    void set_start_places(gamedata::StartPlaces places) { m_start_places = std::move(places); }
    // What is missing, and what to type; empty: nothing.
    [[nodiscard]] std::string const& why_not(link::Expansion version) const noexcept;

private:
    struct Game
    {
        std::map<std::uint32_t, Race> races;
        std::optional<gamedata::GameChannels> channels;
        std::map<std::uint32_t, TextEmote> emotes;
        std::optional<gamedata::Places> places; // always
        std::optional<Magic> magic;
        std::optional<Growth> growth;
        std::string why_not;
    };
    [[nodiscard]] Game& game(link::Expansion version) { return m_games.at(static_cast<std::size_t>(version)); }

    std::array<Game, link::expansion_count> m_games;
    gamedata::StartStats m_stats;
    gamedata::StartPlaces m_start_places;
};

} // namespace cm::map
