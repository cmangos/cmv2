// SPDX-License-Identifier: MIT
// The places one discovers: by going there, by coming to a map, by landing; what its client is told, what it earns, what is kept. On real ground too with
// CM_REAL_CLIENT_DATA, a folder cm_extract wrote.
#include "map/tests/FlightsPlay.h"

#include "extract/manifest/Manifest.h"
#include "map/world/Exploration.h"
#include "map/world/Travel.h"
#include "rules/Game.h"
#include "terrain/TerrainFile.h"

#include <cm/paths/Paths.h>

#include <cmath>
#include <cstdlib>

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;
using gamedata::Explorable;

namespace
{

constexpr std::uint32_t first_part = 9;   // where they stand: no level
constexpr std::uint32_t village = 87;     // from 70 yards on
constexpr std::uint32_t forest = 12;      // from 170
constexpr std::uint32_t for_all = 4197;   // from 400: known without going there
constexpr std::uint32_t hill = 108;       // from 560, where the taxi lands
constexpr std::uint32_t elsewhere = 415;  // on the map 1
constexpr std::uint32_t last_of_all = 50; // the greatest bit 1.12.1 has a place for
constexpr std::uint32_t beyond = 51;

struct Strip
{
    float from = 0;
    float to = 0;
    std::uint32_t area = 0;
};

terrain::Terrain ground(Expansion version, std::uint32_t map, float x, float y, std::vector<Strip> const& strips)
{
    std::map<std::pair<std::uint32_t, std::uint32_t>, terrain::Tile> tiles;
    for (auto const& strip : strips)
        for (float at = strip.from; at < strip.to; at += 5)
            for (float const side : {-40.0F, 0.0F, 40.0F})
            {
                auto const chunk = terrain::chunk_of(x + at, y + side).value();
                tiles[{terrain::tile_row(chunk), terrain::tile_column(chunk)}].areas.at(terrain::chunk_in_tile(chunk)) = static_cast<std::uint16_t>(strip.area);
            }
    terrain::TerrainFile file{version, map};
    for (auto const& [where, tile] : tiles)
        file.tile(where.first, where.second, encode(tile));
    return terrain::Terrain::parse(file.bytes({{first_part, forest}, {village, forest}}), version, map).value();
}

struct Exploring : Flying
{
    explicit Exploring(Expansion given) : Flying(given)
    {
        terrain::Terrains all;
        all.add(0, ground(given, 0, home_x, home_y, {{-60, 70, first_part}, {70, 170, village}, {170, 400, forest}, {400, 500, for_all}, {560, 700, hill}}));
        all.add(1, ground(given, 1, 100, 200, {{-60, 60, elsewhere}}));
        shared_tables->set_terrain(given, std::move(all));
        shared_tables->set_explorable(given, gamedata::Table<Explorable>{{{.id = first_part, .bit = 39, .level = 0, .name = "First Part"}, {.id = village, .bit = 40, .level = 5, .name = "Village"},
            {.id = forest, .bit = 63, .level = 10, .name = "Forest"}, {.id = for_all, .bit = 64, .level = -1, .name = "For All"}, {.id = hill, .bit = 300, .level = 20, .name = "Hill of the Forest"},
            {.id = elsewhere, .bit = 1, .level = 1, .name = "Elsewhere"}, {.id = last_of_all, .bit = 2047, .level = 1, .name = "Last"}, {.id = beyond, .bit = 2048, .level = 1, .name = "Beyond"}}});
        open();
    }
    void come(Guid guid, std::uint8_t level, std::int64_t xp = 0, float x = home_x)
    {
        auto who = character(guid, priest, {}, level, x);
        who.progress.xp = xp;
        who.progress.money = 10'000;
        who.progress.health = 100;
        who.progress.played_total = 100; // the film of its race is over
        who.rows.character_sheet->outfit_given = true;
        enter(std::move(who));
    }
    void walk_to(Guid guid, float x)
    {
        told.clear();
        move(guid, home_x + x);
        turn();
    }
    // What it was told it discovered: the area, the experience.
    [[nodiscard]] std::vector<std::pair<std::uint32_t, std::uint32_t>> found(Guid guid) const
    {
        std::vector<std::pair<std::uint32_t, std::uint32_t>> out;
        for (auto const& body : heard(guid, Opcode::SMSG_EXPLORATION_EXPERIENCE))
        {
            bytes::Reader r{body};
            auto const area = r.u32();
            auto const experience = r.u32();
            BOOST_TEST(r.at_end());
            out.emplace_back(area, experience);
        }
        return out;
    }
    [[nodiscard]] bool shows(Guid guid, std::uint32_t bit) { return (word(guid, Field::PLAYER_EXPLORED_ZONES_1, static_cast<std::uint16_t>(bit / 32)) >> (bit % 32) & 1U) != 0; }
    [[nodiscard]] std::vector<std::uint8_t> kept(Guid guid)
    {
        auto const rows = state(guid).rows;
        return rows.character_bits ? rows.character_bits->explored_areas : std::vector<std::uint8_t>{};
    }
    std::vector<std::string> says(Guid guid, std::string const& line)
    {
        told.clear();
        type(guid, line);
        return lines(guid);
    }
    [[nodiscard]] std::ptrdiff_t place_of(Opcode what) const { return std::ranges::find(told, what, &Told::opcode) - told.begin(); }
};

using Places = std::vector<std::pair<std::uint32_t, std::uint32_t>>;

} // namespace

BOOST_AUTO_TEST_SUITE(exploration)

// As an official server told it: a place of level 53, to one of level 3.
BOOST_DATA_TEST_CASE(its_packet, each_version, version)
{
    client::VersionOf const scope{version};
    BOOST_TEST((client::write_discovery({.area = 1767, .experience = 70}) == Bytes{0xE7, 0x06, 0, 0, 0x46, 0, 0, 0}));
}

BOOST_DATA_TEST_CASE(it_discovers_as_it_walks, each_version, version)
{
    Exploring play{version};
    play.come(1, 3);
    BOOST_TEST((play.found(1) == Places{{first_part, 0}})); // no level: told all the same
    // Before its client has its player, that knows the place already.
    BOOST_TEST(play.place_of(Opcode::SMSG_EXPLORATION_EXPERIENCE) < play.place_of(Opcode::SMSG_UPDATE_OBJECT));
    BOOST_TEST((play.place_of(Opcode::SMSG_EXPLORATION_EXPERIENCE) < play.place_of(Opcode::SMSG_INIT_WORLD_STATES)) == (version != Expansion::classic));
    auto const self = play.created(1, 1);
    BOOST_TEST_REQUIRE(self.has_value());
    auto const field = client::slot(Field::PLAYER_EXPLORED_ZONES_1).value();
    BOOST_TEST(field.size == (version == Expansion::classic ? 64 : 128));
    BOOST_TEST(self->values.at(field.position + 1U) == 1U << 7);

    play.walk_to(1, 30);
    BOOST_TEST(play.found(1).empty()); // it knows it
    play.walk_to(1, 110);
    BOOST_TEST((play.found(1) == Places{{village, 45}}));
    BOOST_TEST(play.heard(1, Opcode::SMSG_LOG_XPGAIN).empty()); // its client would write it twice
    BOOST_TEST((play.shows(1, 40) && !play.shows(1, 63)));      // the part alone, not its zone
    BOOST_TEST(play.field(1, Field::PLAYER_XP) == 45U);
    // Its map and its experience: one update.
    auto const updates = play.heard(1, Opcode::SMSG_UPDATE_OBJECT);
    BOOST_TEST_REQUIRE(updates.size() == 1U);
    auto const update = client::read_values_update(updates.front()).value();
    BOOST_TEST((update.set.at(field.position + 1U) && update.set.at(client::slot(Field::PLAYER_XP)->position)));
    play.walk_to(1, 250);
    BOOST_TEST((play.found(1) == Places{{forest, 70}})); // as a place of level 8
    play.walk_to(1, 450);
    BOOST_TEST((play.found(1).empty() && !play.shows(1, 64))); // all know it
    play.walk_to(1, 110);
    BOOST_TEST(play.found(1).empty());

    // It comes back: it knows them, its client too.
    auto who = play.state(1);
    BOOST_TEST((who.rows.character_bits->explored_areas == std::vector<std::uint8_t>{0, 0, 0, 0, 0x80, 0x01, 0, 0x80}));
    play.world->remove(1);
    play.told.clear();
    play.enter(std::move(who));
    BOOST_TEST(play.found(1).empty());
    BOOST_TEST(play.created(1, 1)->values.at(field.position + 1U) == (1U << 7 | 1U << 8 | 1U << 31));
    play.walk_to(1, 250);
    BOOST_TEST(play.found(1).empty());
}

// A yard at a time: within a few of the edge, which is at 50 yards.
BOOST_AUTO_TEST_CASE(small_steps)
{
    Exploring play{Expansion::tbc};
    play.come(1, 3, 0, home_x + 20);
    BOOST_TEST_REQUIRE((play.found(1) == Places{{first_part, 0}}));
    play.told.clear();
    for (int i = 20; i < 56; ++i)
    {
        play.move(1, home_x + static_cast<float>(i));
        play.turn();
        if (i < 49)
            BOOST_TEST_REQUIRE(play.found(1).empty());
    }
    BOOST_TEST((play.found(1) == Places{{village, 45}}));
}

BOOST_DATA_TEST_CASE(it_gains_a_level_by_it, each_version, version)
{
    Exploring play{version};
    play.come(1, 1, 380);
    play.walk_to(1, 110);
    BOOST_TEST((play.found(1) == Places{{village, 45}}));
    BOOST_TEST((play.field(1, Field::UNIT_FIELD_LEVEL) == 2U && play.field(1, Field::PLAYER_XP) == 25U));
    BOOST_TEST(play.place_of(Opcode::SMSG_LEVELUP_INFO) < play.place_of(Opcode::SMSG_EXPLORATION_EXPERIENCE));
    // The last level: nothing more, and told.
    play.type(1, std::format(".level {}", gamedata::last_level(version)));
    play.walk_to(1, 250);
    BOOST_TEST((play.found(1) == Places{{forest, 0}}));
    BOOST_TEST(play.shows(1, 63));
}

BOOST_AUTO_TEST_CASE(a_server_has_it_otherwise)
{
    Exploring play{Expansion::wotlk};
    auto game = rules::original_game(Expansion::wotlk);
    BOOST_REQUIRE((game.rules.set(rules::Rule::xp_rate_explore, 2) && game.rules.set(rules::Rule::xp_explore_above, 1) && game.rules.set(rules::Rule::xp_explore_loss, 20)));
    game.explore[5] = 50;
    play.world->set_game(std::make_shared<rules::Game const>(game));
    play.come(1, 8);
    play.walk_to(1, 110);
    BOOST_TEST((play.found(1) == Places{{village, 60}})); // 50, 40 of a hundred lost, twice
}

BOOST_DATA_TEST_CASE(the_dead_discover_nothing, each_version, version)
{
    Exploring play{version};
    play.come(1, 3);
    play.type(1, ".die");
    play.say(1, Opcode::CMSG_REPOP_REQUEST);
    play.turn();
    play.walk_to(1, 110);
    BOOST_TEST((play.found(1).empty() && !play.shows(1, 40)));
    play.type(1, ".revive");
    play.turn();
    BOOST_TEST((play.found(1) == Places{{village, 45}})); // where it lives again
}

// Above the village and the forest: only where it lands.
BOOST_DATA_TEST_CASE(a_taxi, each_version, version)
{
    Exploring play{version};
    play.come(1, 3);
    play.told.clear();
    BOOST_REQUIRE((world::take_off(play.map(1), play.entity(1), {.nodes = std::array{stormwind, westfall}, .visited = false}) == client::TaxiReply::leaves));
    for (int i = 0; i < 600 && play.flies(1); ++i)
    {
        BOOST_TEST_REQUIRE(play.found(1).empty());
        play.turn();
    }
    BOOST_TEST_REQUIRE(!play.flies(1));
    play.turn();
    BOOST_TEST((play.found(1) == Places{{hill, 70}}));
    BOOST_TEST((!play.shows(1, 40) && !play.shows(1, 63)));
}

BOOST_DATA_TEST_CASE(it_is_sent_elsewhere, each_version, version)
{
    Exploring play{version};
    play.come(1, 1, 399);
    play.told.clear();
    play.type(1, std::format(".go {} {} {}", home_x + 110, home_y, home_z));
    play.turn();
    BOOST_TEST((play.found(1) == Places{{village, 45}}));
    play.told.clear();
    play.type(1, ".go 100 200 30 1");
    play.turn();
    BOOST_TEST(play.found(1).empty()); // nothing on the road
    play.say(1, Opcode::MSG_MOVE_WORLDPORT_ACK);
    play.turn();
    BOOST_TEST((play.found(1) == Places{{elsewhere, 10}}));
    BOOST_TEST(play.place_of(Opcode::SMSG_EXPLORATION_EXPERIENCE) < play.place_of(Opcode::SMSG_UPDATE_OBJECT));
    BOOST_TEST((play.shows(1, 1) && play.shows(1, 40)));
    BOOST_TEST(play.field(1, Field::PLAYER_XP) == 54U); // 399 + 45 - 400, then 10
}

// The level it gains where it comes: its client is told once it has its player.
BOOST_DATA_TEST_CASE(a_level_as_it_comes, each_version, version)
{
    Exploring play{version};
    play.come(1, 1, 399, home_x + 110);
    BOOST_TEST((play.found(1) == Places{{village, 45}}));
    BOOST_TEST((play.field(1, Field::UNIT_FIELD_LEVEL) == 2U && play.field(1, Field::PLAYER_XP) == 44U));
    BOOST_TEST(play.place_of(Opcode::SMSG_LEVELUP_INFO) > play.place_of(Opcode::SMSG_UPDATE_OBJECT));
}

BOOST_DATA_TEST_CASE(a_game_master_shows_and_hides, each_version, version)
{
    Exploring play{version};
    play.come(1, 3);
    bool const old = version == Expansion::classic; // its client has no place for the last one
    BOOST_TEST(play.says(1, ".explore") == (std::vector<std::string>{"First Part (9), level 0: discovered.", "1 places discovered, of 8."}), boost::test_tools::per_element());
    BOOST_TEST(play.says(1, ".explore all").back() == (old ? "6 places discovered, of 8." : "7 places discovered, of 8."));
    BOOST_TEST((play.found(1).empty() && play.field(1, Field::PLAYER_XP) == 0U)); // nothing is earned
    BOOST_TEST((play.shows(1, 2047) && !play.shows(1, 64)));
    BOOST_TEST(play.kept(1).size() == (old ? 256U : 257U));
    BOOST_TEST(play.says(1, ".explore none").back() == "0 places discovered, of 8.");
    BOOST_TEST((play.kept(1).empty() && !play.shows(1, 39)));
    BOOST_TEST(play.says(1, ".explore village").back() == "Village (87): discovered.");
    BOOST_TEST(play.says(1, ".explore 87").back() == "Village (87): discovered already.");
    BOOST_TEST(play.says(1, ".explore remove 87").back() == "Village (87): not discovered any more.");
    BOOST_TEST(play.says(1, ".explore remove village").back() == "Village (87): it was not discovered.");
    BOOST_TEST(play.says(1, ".explore l") == (std::vector<std::string>{"Which one?", "Last (50)", "Village (87)", "Hill of the Forest (108)", "Elsewhere (415)", "For All (4197)"}), boost::test_tools::per_element());
    BOOST_TEST(play.says(1, ".explore nowhere").back().starts_with("There is no such place."));
    // Gone and back: it discovers it once more.
    play.walk_to(1, 110);
    BOOST_TEST((play.found(1) == Places{{village, 45}}));
}

// What the real clients have: each place has room in the fields, and the ground says which one it is; the inside of a building before the ground.
BOOST_AUTO_TEST_CASE(on_the_ground_of_the_real_clients)
{
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    if (where == nullptr)
    {
        BOOST_TEST_MESSAGE("CM_REAL_CLIENT_DATA is not set: passed over");
        return;
    }
    for (auto const version : {Expansion::classic, Expansion::tbc, Expansion::wotlk})
    {
        Flying play{version};
        auto client = gamedata::ClientData::open(paths::from_utf8(where), version);
        BOOST_TEST_REQUIRE(client.has_value());
        play.shared_tables->set_explorable(version, client->read<Explorable>().value());
        auto const& places = play.shared_tables->explorable(version);
        BOOST_TEST(places.size() > 1000U);
        auto const words = client::slot(Field::PLAYER_EXPLORED_ZONES_1)->size;
        for (auto const& place : places.rows())
            BOOST_TEST(place.bit / 32 < words, place.id);
        auto terrains = terrain::Terrains::open(paths::from_utf8(where), version, std::array{0U});
        if (terrains.maps() == 0)
        {
            BOOST_TEST_MESSAGE("no terrain there: passed over");
            continue;
        }
        play.shared_tables->set_terrain(version, std::move(terrains));
        play.open();
        play.arrive(1);
        auto const goes = [&](float x, float y, float z) {
            play.told.clear();
            play.type(1, std::format(".go {} {} {}", x, y, z));
            play.turn();
            std::vector<std::uint32_t> out;
            for (auto const& body : play.heard(1, Opcode::SMSG_EXPLORATION_EXPERIENCE))
                out.push_back(bytes::Reader{body}.u32());
            return out;
        };
        BOOST_TEST(play.heard(1, Opcode::SMSG_EXPLORATION_EXPERIENCE).size() == 1U); // Northshire
        BOOST_TEST((goes(-9464, 62, 56) == std::vector<std::uint32_t>{87}));         // Goldshire
        BOOST_TEST((goes(-8916.66F, -190.41F, 98.6F) == std::vector<std::uint32_t>{24})); // Northshire Abbey, by its building alone
    }
}

BOOST_AUTO_TEST_SUITE_END()
