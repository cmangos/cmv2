// SPDX-License-Identifier: MIT
// What the worlds know of the game: for each version, the races, the emotes, the places, the skills and the spells from the client's data; and
// the tables of ours (StartStats.h, StartPlaces.h, BaseStats.h). Without the client's data, the races of the game and its continents are known
// all the same; the emotes have no animation, the places no name, and nobody casts anything.
#pragma once

#include "game/spells/ClassMasks.h"
#include "game/spells/Companions.h"
#include "game/spells/ProcTable.h"
#include "game/spells/Stacking.h"
#include "game/talents/Tree.h"
#include "gamedata/BaseStats.h"
#include "gamedata/Bodies.h"
#include "gamedata/Characters.h"
#include "gamedata/Explorable.h"
#include "gamedata/Factions.h"
#include "gamedata/Flights.h"
#include "gamedata/GameChannels.h"
#include "gamedata/Graveyards.h"
#include "gamedata/ItemBonuses.h"
#include "gamedata/ItemCards.h"
#include "gamedata/Places.h"
#include "gamedata/SpellTables.h"
#include "gamedata/StartBars.h"
#include "gamedata/StartPlaces.h"
#include "gamedata/StartSkills.h"
#include "gamedata/StartStats.h"
#include "gamedata/StatTables.h"
#include "gamedata/Table.h"
#include "gamedata/Titles.h"
#include "gamedata/Transports.h"
#include "rules/Game.h"
#include "terrain/Objects.h"
#include "terrain/Terrains.h"

#include <cm/link/Expansion.h>
#include <cm/link/msg/Realm.h>

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace cm::map
{

// What the bags of a bank cost, by their number, from 1.
struct BankSlotPrice
{
    std::uint32_t id = 0;
    std::uint32_t cost = 0; // copper

    static constexpr auto table() { return gamedata::describe("dbc_bank_bag_slot_prices", gamedata::column<&BankSlotPrice::cost>("Cost")); }
};

// A place of the world, however small.
struct AreaRules
{
    std::uint32_t id = 0;
    std::uint32_t flags = 0;

    static constexpr auto table() { return gamedata::describe("dbc_area_table", gamedata::column<&AreaRules::flags>("Flags")); }
};

struct Race
{
    std::array<std::uint32_t, 2> display{}; // male, female
    std::uint32_t faction = 0;              // of FactionTemplate
    link::Faction side = link::Faction::alliance;
    std::uint32_t film = 0; // of CinematicSequences: told the first time it plays; 0: the client's data are not there
};

struct TextEmote
{
    std::uint32_t emote = 0; // its animation; 0: none
    bool lasts = false;      // until its player moves
};

// The skills, the spells and the talents of the client.
struct Magic
{
    gamedata::SkillData skills;
    gamedata::SpellData spells;
    talents::Data talents{};
    spells::ClassMasks masks{}; // which spells the talents change
    spells::Companions companions{}; // what comes with some, in the original game
};
// What makes the characteristics.
struct Growth
{
    gamedata::BaseStats base;
    gamedata::StatTables rates; // without the client's data, since 2.4.3: no chance, nothing that comes back
    std::optional<gamedata::ItemBonuses> items{}; // the enchantments, the sets; nothing: likewise
};

// Where the cards of its items are, in this folder.
[[nodiscard]] std::filesystem::path item_file(std::filesystem::path const& folder, link::Expansion version);

// Whom the graveyards serve, when somebody wrote it: beside client.db.
inline constexpr std::string_view graveyards_file = "graveyards.txt";
// Which spells the talents change, when somebody wrote what the clients before 3.3.5a lack: likewise.
inline constexpr std::string_view spell_masks_file = "spell_masks.txt";
// What sets off the auras that go off on an event, when somebody says it otherwise than we do: likewise (game/spells/ProcTable.h).
inline constexpr std::string_view procs_file = "procs.txt";

class Tables
{
public:
    [[nodiscard]] static std::shared_ptr<Tables const> read(std::filesystem::path const& client_data,
        std::filesystem::path const& items = {}); // where the cards of the items are; empty: there are none
    // Without any file: the races, and what a test gives.
    explicit Tables(gamedata::StartStats stats = {});

    [[nodiscard]] std::optional<Race> race(link::Expansion version, std::uint8_t race) const;
    // Its class's when that one has its own, else its race's; 0: none.
    [[nodiscard]] std::uint32_t film(link::Expansion version, std::uint8_t race, std::uint8_t class_id) const;
    void set_film(link::Expansion version, std::uint8_t race, std::uint32_t film);
    void set_class_film(link::Expansion version, std::uint8_t class_id, std::uint32_t film) { game(version).class_films[class_id] = film; }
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
    // Null: there are none, and items_why_not() says why.
    [[nodiscard]] std::shared_ptr<gamedata::ItemCards const> const& item_cards(link::Expansion version) const { return m_games.at(static_cast<std::size_t>(version)).items; }
    void set_item_cards(link::Expansion version, gamedata::ItemCards cards);
    [[nodiscard]] std::string const& items_why_not(link::Expansion version) const { return m_games.at(static_cast<std::size_t>(version)).items_why_not; }
    // What the characters begin with; empty without the client's data.
    [[nodiscard]] gamedata::Table<gamedata::CharStartOutfit> const& outfits(link::Expansion version) const { return m_games.at(static_cast<std::size_t>(version)).outfits; }
    void set_outfits(link::Expansion version, gamedata::Table<gamedata::CharStartOutfit> outfits) { game(version).outfits = std::move(outfits); }
    [[nodiscard]] gamedata::Table<BankSlotPrice> const& bank_prices(link::Expansion version) const { return m_games.at(static_cast<std::size_t>(version)).bank_prices; }
    void set_bank_prices(link::Expansion version, gamedata::Table<BankSlotPrice> prices) { game(version).bank_prices = std::move(prices); }
    [[nodiscard]] gamedata::Table<AreaRules> const& areas(link::Expansion version) const { return m_games.at(static_cast<std::size_t>(version)).areas; }
    void set_areas(link::Expansion version, gamedata::Table<AreaRules> areas) { game(version).areas = std::move(areas); }
    // Where the dead come back; none is known without the client's data.
    [[nodiscard]] gamedata::Graveyards const& graveyards(link::Expansion version) const { return m_games.at(static_cast<std::size_t>(version)).graveyards; }
    void set_graveyards(link::Expansion version, gamedata::Graveyards graveyards) { game(version).graveyards = std::move(graveyards); }
    // The nodes and the paths of the taxis; none is known without the client's data.
    [[nodiscard]] gamedata::Flights const& flights(link::Expansion version) const { return m_games.at(static_cast<std::size_t>(version)).flights; }
    void set_flights(link::Expansion version, gamedata::Flights flights) { game(version).flights = std::move(flights); }
    // The ways of the ships and of the elevators; likewise.
    [[nodiscard]] gamedata::Transports const& transports(link::Expansion version) const { return m_games.at(static_cast<std::size_t>(version)).transports; }
    void set_transports(link::Expansion version, gamedata::Transports transports) { game(version).transports = std::move(transports); }
    // Those one has a reputation with, and the titles; none is known without the client's data.
    [[nodiscard]] gamedata::Factions const& factions(link::Expansion version) const { return m_games.at(static_cast<std::size_t>(version)).factions; }
    void set_factions(link::Expansion version, gamedata::Factions factions) { game(version).factions = std::move(factions); }
    [[nodiscard]] gamedata::Table<gamedata::Title> const& titles(link::Expansion version) const { return m_games.at(static_cast<std::size_t>(version)).titles; }
    void set_titles(link::Expansion version, gamedata::Table<gamedata::Title> titles) { game(version).titles = std::move(titles); }
    // What the displays of its units come to: of size 1 all of them, without the client's data.
    [[nodiscard]] gamedata::Shapes const& shapes(link::Expansion version) const { return m_games.at(static_cast<std::size_t>(version)).shapes; }
    void set_shapes(link::Expansion version, gamedata::Shapes shapes) { game(version).shapes = std::move(shapes); }
    // The places one discovers; likewise.
    [[nodiscard]] gamedata::Table<gamedata::Explorable> const& explorable(link::Expansion version) const { return m_games.at(static_cast<std::size_t>(version)).explorable; }
    void set_explorable(link::Expansion version, gamedata::Table<gamedata::Explorable> places) { game(version).explorable = std::move(places); }
    [[nodiscard]] gamedata::StartStats const& stats() const noexcept { return m_stats; }
    // Null: the client's data are not there.
    [[nodiscard]] Magic const* magic(link::Expansion version) const noexcept;
    // `procs`: more lines for its auras that go off on an event, over ours.
    void set_magic(link::Expansion version, Magic magic, std::string_view procs = {});
    // Which of its auras go together on someone. Null: likewise.
    [[nodiscard]] spells::Stacking const* stacking(link::Expansion version) const noexcept;
    // What sets off its auras. Null: likewise.
    [[nodiscard]] spells::ProcTable const* procs(link::Expansion version) const noexcept;
    // Null: our tables are not there; a character then has what it begins with, whatever its level.
    [[nodiscard]] Growth const* growth(link::Expansion version) const noexcept;
    void set_growth(link::Expansion version, Growth growth);
    [[nodiscard]] gamedata::StartPlaces const& start_places() const noexcept { return m_start_places; }
    void set_start_places(gamedata::StartPlaces places) { m_start_places = std::move(places); }
    [[nodiscard]] gamedata::StartBars const& start_bars() const noexcept { return m_start_bars; }
    void set_start_bars(gamedata::StartBars bars) { m_start_bars = std::move(bars); }
    // The ground and the walls of its maps. Null: there are none, one sees through everything.
    [[nodiscard]] terrain::Terrains const* terrain(link::Expansion version) const noexcept { return m_games.at(static_cast<std::size_t>(version)).terrain.get(); }
    void set_terrain(link::Expansion version, terrain::Terrains terrains) { game(version).terrain = std::make_shared<terrain::Terrains const>(std::move(terrains)); }
    // What the objects of the game are made of, by their display. Null: one sees through them all, and objects_why_not() says why.
    [[nodiscard]] terrain::Objects const* objects(link::Expansion version) const noexcept { return m_games.at(static_cast<std::size_t>(version)).objects.get(); }
    void set_objects(link::Expansion version, terrain::Objects objects) { game(version).objects = std::make_shared<terrain::Objects const>(std::move(objects)); }
    [[nodiscard]] std::string const& objects_why_not(link::Expansion version) const noexcept { return m_games.at(static_cast<std::size_t>(version)).objects_why_not; }
    // What is missing, and what to type; empty: nothing.
    [[nodiscard]] std::string const& why_not(link::Expansion version) const noexcept;

private:
    struct Game
    {
        std::map<std::uint32_t, Race> races;
        std::map<std::uint32_t, std::uint32_t> class_films;
        std::optional<gamedata::GameChannels> channels;
        std::map<std::uint32_t, TextEmote> emotes;
        std::optional<gamedata::Places> places; // always
        gamedata::Graveyards graveyards;
        gamedata::Flights flights;
        gamedata::Transports transports;
        gamedata::Factions factions;
        gamedata::Table<gamedata::Title> titles;
        gamedata::Shapes shapes;
        gamedata::Table<gamedata::Explorable> explorable;
        std::optional<Magic> magic;
        std::optional<spells::Stacking> stacking;
        std::optional<spells::ProcTable> procs; // of `magic`
        std::optional<Growth> growth;
        std::shared_ptr<gamedata::ItemCards const> items;
        std::string items_why_not = "none were given";
        gamedata::Table<gamedata::CharStartOutfit> outfits;
        gamedata::Table<BankSlotPrice> bank_prices;
        gamedata::Table<AreaRules> areas;
        std::shared_ptr<terrain::Terrains const> terrain;
        std::shared_ptr<terrain::Objects const> objects;
        std::string objects_why_not = "none were given";
        std::string why_not;
    };
    [[nodiscard]] Game& game(link::Expansion version) { return m_games.at(static_cast<std::size_t>(version)); }

    std::array<Game, link::expansion_count> m_games;
    gamedata::StartStats m_stats;
    gamedata::StartPlaces m_start_places;
    gamedata::StartBars m_start_bars;
};

} // namespace cm::map
