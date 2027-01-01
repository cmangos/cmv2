// SPDX-License-Identifier: MIT
// The tables of the rules as those who play by them want them; and their originals, in the program: the texts of data/, where a line may be for
// several races, classes and versions at once.
#pragma once

#include "game/combat/Breaks.h"
#include "game/combat/PowerShares.h"
#include "game/rewards/Explore.h"
#include "game/rewards/Quests.h"
#include "game/spells/Companions.h"
#include "gamedata/Avoidance.h"
#include "gamedata/BaseStats.h"
#include "gamedata/Bodies.h"
#include "gamedata/Flights.h"
#include "gamedata/Forms.h"
#include "gamedata/StartBars.h"
#include "gamedata/StartPlaces.h"
#include "gamedata/StartStats.h"
#include "gamedata/Transports.h"
#include "rules/Climates.h"
#include "rules/Database.h"

#include <cm/bytes/Expected.h>
#include <cm/link/Expansion.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace cm::rules
{

[[nodiscard]] cm::expected<AllRows, std::string> originals(); // fails when a text of ours is wrong: a mistake of the program

struct Game // of a realm, all changes made
{
    Rules rules;
    cm::expected<gamedata::BaseStats, std::string> base = cm::unexpected(std::string{"nobody read them yet"});
    gamedata::StartPlaces places;
    gamedata::StartStats stats;
    gamedata::StartBars bars;
    rewards::QuestTables quests; // empty in the original: the program does not have them
    rewards::ExploreTable explore;
    combat::PowerShares powers;  // of the spells
    Climates climates;           // by area: what the weather is like
    gamedata::FlightMounts mounts;
    gamedata::FlightJunctions junctions;
    gamedata::ShipKinds ships; // one that a server adds has no name
    spells::CompanionRows companions;
    gamedata::Forms forms;
    combat::BreakTable breaks;
    gamedata::ClassAvoidance avoidance;
    gamedata::Bodies bodies;
};
[[nodiscard]] AllRows const& the_originals(); // read once
[[nodiscard]] Game const& original_game(link::Expansion version); // nothing changed; made once
[[nodiscard]] Game game_of(AllRows const& originals, std::vector<Change> const& changed, std::int64_t realm, link::Expansion version);

// Where a new character begins; nothing: such a one cannot be made.
[[nodiscard]] std::optional<gamedata::StartPlace> start_place_of(
    std::vector<Change> const& changed, std::int64_t realm, link::Expansion version, std::uint8_t race, std::uint8_t class_id);

} // namespace cm::rules
