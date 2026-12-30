// SPDX-License-Identifier: MIT
// What the worlds know of the game: for each version, the races, the emotes and the places from the client's data, and the start table of
// ours (StartStats.h). Without the client's data, the races of the game and its continents are known all the same; the emotes have no
// animation, the places no name.
#pragma once

#include "gamedata/GameChannels.h"
#include "gamedata/Places.h"
#include "gamedata/StartStats.h"

#include <cm/link/Expansion.h>
#include <cm/link/msg/Realm.h>

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>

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

class Tables
{
public:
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
    // What is missing, and what to type; empty: nothing.
    [[nodiscard]] std::string const& why_not(link::Expansion version) const noexcept;

private:
    struct Game
    {
        std::map<std::uint32_t, Race> races;
        std::optional<gamedata::GameChannels> channels;
        std::map<std::uint32_t, TextEmote> emotes;
        std::optional<gamedata::Places> places; // always
        std::string why_not;
    };
    [[nodiscard]] Game& game(link::Expansion version) { return m_games.at(static_cast<std::size_t>(version)); }

    std::array<Game, link::expansion_count> m_games;
    gamedata::StartStats m_stats;
};

} // namespace cm::map
