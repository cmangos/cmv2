// SPDX-License-Identifier: MIT
// Afraid, or confused: the server leads the player. On a flat ground, with a wall or without.
#include "map/tests/ControlsPlay.h"

#include "game/client/packets/Paths.h"
#include "map/world/Death.h"
#include "map/world/Drives.h"
#include "map/world/Target.h"
#include "terrain/SceneryFile.h"
#include "terrain/TerrainFile.h"

#include <cm/paths/Paths.h>

#include <cmath>
#include <cstdlib>
#include <random>

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;

namespace
{

constexpr std::uint32_t confused = 0x400000;
constexpr std::uint32_t fleeing = 0x800000;

// All flat at the height of the players; `wall`: so many yards beyond the first, 20 wide.
terrain::Terrains plain(Expansion version, float wall = 0)
{
    terrain::Tile tile;
    tile.heights.resize(terrain::chunk_count);
    for (auto& chunk : tile.heights)
        chunk.fill(home_z);
    terrain::TerrainFile file{version, 0};
    for (std::uint32_t row = 47; row <= 49; ++row)
        for (std::uint32_t column = 31; column <= 33; ++column)
            file.tile(row, column, encode(tile));
    auto ground = terrain::Terrain::parse(file.bytes(), version, 0).value();
    if (wall != 0)
    {
        terrain::ModelSource its;
        its.building = true;
        auto& group = its.groups.emplace_back();
        group.vertices = {{0, -10, -1}, {0, 10, -1}, {0, 10, 4}, {0, -10, 4}};
        group.triangles = {{{0, 1, 2}, false}, {{0, 2, 3}, false}};
        auto const models = terrain::models_bytes(version, {encode(its)});
        terrain::Placement one{.where = {home_x + wall, home_y, home_z}, .box = {}, .model = 0};
        one.box = box_of(one, its.box().value());
        auto all = std::make_shared<terrain::Models const>(terrain::Models::parse(models, version).value());
        ground.set_scenery(terrain::Scenery::parse(terrain::scenery_bytes(version, 0, terrain::print_of(models), {&one, 1}, {}), version, 0, std::move(all)).value());
    }
    terrain::Terrains out;
    out.add(0, std::move(ground));
    return out;
}

class Afraid : public Held
{
public:
    explicit Afraid(Expansion given, terrain::Terrains ground) : Held(given, std::move(ground)) {}
    [[nodiscard]] world::Place place() { return map(2).place(entity(2)); }
    [[nodiscard]] float from_start() { return std::hypot(place().x - (home_x + 3), place().y - home_y); }
    [[nodiscard]] std::uint32_t led() { return field(2, Field::UNIT_FIELD_FLAGS) & (confused | fleeing); }
    [[nodiscard]] std::vector<client::UnitMove> moves(Guid seen_by) const
    {
        std::vector<client::UnitMove> out;
        for (auto const& body : heard(seen_by, Opcode::SMSG_MONSTER_MOVE))
            out.push_back(client::read_unit_move(body).value());
        return out;
    }
    [[nodiscard]] std::vector<int> control() const
    {
        std::vector<int> out;
        for (auto const& body : heard(2, Opcode::SMSG_CLIENT_CONTROL_UPDATE))
            out.push_back(body.back());
        return out;
    }
};

} // namespace

BOOST_AUTO_TEST_SUITE(led_by_the_server)

BOOST_DATA_TEST_CASE(it_flees_then_leads_itself, each_version, version)
{
    Afraid play{version, plain(version)};
    play.say(2, Opcode::CMSG_SET_SELECTION, {1, 0, 0, 0, 0, 0, 0, 0});
    play.say(2, Opcode::CMSG_ATTACKSWING, client::write_attack_swing(1));
    play.turn();
    BOOST_TEST_REQUIRE(world::target_of(play.map(2), play.entity(2)) == 1U);
    play.told.clear();
    // Lands, then away from 1 without turning aside, 30 yards.
    play.map(2).registry().ctx().get<world::Dice>().roll = [] { return 0.5F; };
    world::put_aura(play.map(2), play.entity(2), {.spell = *world::spell_of(play.map(2), id::fear), .caster = 1, .level = 60, .effects = 1, .harmful = true, .lasts = 8s});
    world::settle(play.map(2), play.entity(2));
    // In the order of the official servers: the control, it stops, it goes, no more attack, and the aura.
    std::string const order = "SMSG_CLIENT_CONTROL_UPDATE SMSG_MONSTER_MOVE SMSG_MONSTER_MOVE SMSG_ATTACKSTOP";
    auto const names = play.names(2);
    BOOST_TEST(names.starts_with(order + (version == Expansion::wotlk ? " SMSG_AURA_UPDATE" : " SMSG_UPDATE_AURA_DURATION")), names);
    BOOST_TEST(play.led() == fleeing);
    BOOST_TEST(world::target_of(play.map(2), play.entity(2)) == 0U);
    BOOST_TEST(!world::is_attacking(play.map(2), play.entity(2)));
    BOOST_TEST(play.control() == std::vector<int>{0}, boost::test_tools::per_element());
    auto const told = play.moves(3);
    BOOST_TEST_REQUIRE(told.size() == 2U);
    BOOST_TEST(told[0].turned.has_value());
    BOOST_TEST((told[0].points == std::vector{told[0].from}));
    auto const& goes = told[1];
    BOOST_TEST(goes.guid == 2U);
    BOOST_TEST(std::abs(goes.points.back().x - (home_x + 33)) < 0.1F);
    BOOST_TEST(std::abs(goes.points.back().z - home_z) < 0.1F);
    BOOST_TEST(std::abs(static_cast<int>(goes.ms) - 4286) < 20); // 7 yards a second
    // The server knows where it is; what its client says is not heard.
    play.wait(2s);
    BOOST_TEST(std::abs(play.from_start() - 14) < 0.2F);
    play.look(2, 1, home_x - 20, f::forward, Opcode::MSG_MOVE_START_FORWARD);
    BOOST_TEST(std::abs(play.from_start() - 14) < 0.2F);
    play.cast(2, id::whistle);
    BOOST_TEST(!world::is_casting(play.map(2), play.entity(2)));
    BOOST_TEST(play.refused(2) == play.number(spells::CastResult::prevented_by_mechanic));
    // Another way after the first.
    play.wait(3s);
    BOOST_TEST(play.moves(3).size() == 3U);
    play.told.clear();
    play.wait(4s);
    BOOST_TEST(!play.has(2, id::fear));
    BOOST_TEST(play.led() == 0U);
    auto const all = play.names(2);
    BOOST_TEST(all.contains("SMSG_MONSTER_MOVE SMSG_CLIENT_CONTROL_UPDATE"), all);
    BOOST_TEST(play.moves(3).back().points.empty()); // it stops
    BOOST_TEST(play.control() == std::vector<int>{1}, boost::test_tools::per_element());
    BOOST_TEST(world::target_of(play.map(2), play.entity(2)) == 1U);
    auto const there = play.place().x;
    BOOST_TEST(std::abs(play.moves(3).back().from.x - there) < 0.01F);
    play.look(2, 1, there + 1, f::forward, Opcode::MSG_MOVE_START_FORWARD);
    BOOST_TEST(play.place().x == there + 1);
}

BOOST_DATA_TEST_CASE(it_wanders_near, each_version, version)
{
    Afraid play{version, plain(version)};
    std::mt19937 engine{7};
    play.map(2).registry().ctx().get<world::Dice>().roll = [&engine] { return static_cast<float>(engine() >> 8U) / static_cast<float>(1U << 24U); };
    auto const own = play.field(2, Field::UNIT_FIELD_DISPLAYID);
    play.lay(id::sheep, 2);
    BOOST_TEST(play.led() == confused);
    BOOST_TEST(play.field(2, Field::UNIT_FIELD_DISPLAYID) == 856U);
    float farthest = 0;
    for (int i = 0; i < 100; ++i)
    {
        play.turn();
        farthest = std::max(farthest, play.from_start());
    }
    BOOST_TEST(farthest > 1.5F);
    BOOST_TEST(farthest < 4.6F);
    BOOST_TEST(play.moves(3).size() > 10U);
    // Afraid too: it wanders all the same; then it flees.
    play.lay(id::fear, 2);
    BOOST_TEST(play.led() == (confused | fleeing));
    play.wait(3s);
    BOOST_TEST(play.from_start() < 4.6F);
    play.take(id::sheep, 2);
    BOOST_TEST(play.field(2, Field::UNIT_FIELD_DISPLAYID) == own);
    BOOST_TEST(play.led() == fleeing);
    play.wait(2s);
    BOOST_TEST(play.from_start() > 5.0F);
    BOOST_TEST(play.control() == std::vector<int>{0}, boost::test_tools::per_element()); // once
    play.take(id::fear, 2);
    BOOST_TEST(play.control().size() == 2U);
}

BOOST_DATA_TEST_CASE(a_wall_stops_it, each_version, version)
{
    Afraid play{version, plain(version, 10)};
    play.map(2).registry().ctx().get<world::Dice>().roll = [] { return 0.5F; };
    world::put_aura(play.map(2), play.entity(2), {.spell = *world::spell_of(play.map(2), id::fear), .caster = 1, .level = 60, .effects = 1, .harmful = true});
    world::settle(play.map(2), play.entity(2));
    auto const way = play.moves(3).at(1);
    BOOST_TEST(way.points.back().x > home_x + 7);
    BOOST_TEST(way.points.back().x < home_x + 9.5F);
    play.wait(800ms);
    BOOST_TEST(play.place().x > home_x + 7);
}

BOOST_DATA_TEST_CASE(without_a_ground_it_stays, each_version, version)
{
    std::string said; // before the log, that writes in it from another thread until it ends
    Afraid play{version, {}};
    play.log.add_function({.pattern = "%v", .channels = {}, .call = [&said](cm::log::Level, std::string_view line) { said += line; }});
    play.lay(id::fear, 2);
    play.wait(3s);
    BOOST_TEST(play.from_start() == 0.0F);
    BOOST_TEST(play.control() == std::vector<int>{0}, boost::test_tools::per_element());
    play.log.flush();
    BOOST_TEST(said.contains("without the terrain"));
    play.take(id::fear, 2);
    BOOST_TEST(play.control().size() == 2U);
}

// Its client would jump to the end of its way.
BOOST_DATA_TEST_CASE(rooted_on_its_way, each_version, version)
{
    Afraid play{version, plain(version)};
    play.lay(id::fear, 2);
    play.wait(1s);
    play.told.clear();
    play.lay(id::roots, 2);
    BOOST_TEST(play.names(2).starts_with("SMSG_MONSTER_MOVE SMSG_FORCE_MOVE_ROOT"), play.names(2));
    BOOST_TEST(play.moves(2).at(0).points.empty());
    auto const there = play.from_start();
    BOOST_TEST(there > 5.0F);
    play.wait(2s);
    BOOST_TEST(play.from_start() == there);
    BOOST_TEST(play.moves(2).size() == 1U);
    play.take(id::roots, 2);
    play.told.clear();
    play.wait(1s);
    BOOST_TEST(play.moves(2).size() == 1U);
    BOOST_TEST(play.from_start() != there);
    // To die: its client has the control again.
    play.type(1, ".die Playerc");
    BOOST_TEST(play.control() == std::vector<int>{1}, boost::test_tools::per_element());
    BOOST_TEST(!world::is_driven(play.map(2), play.entity(2)));
    BOOST_TEST(play.led() == 0U);
}

// Who comes sees it where it is, and going; its own client, come again, is told that it does not lead it.
BOOST_DATA_TEST_CASE(who_comes_meanwhile, each_version, version)
{
    Afraid play{version, plain(version)};
    play.lay(id::fear, 2);
    play.wait(1s);
    play.enter(4, priest, {}, 60, home_x + 10);
    play.turn();
    auto const seen = play.moves(4);
    BOOST_TEST_REQUIRE(seen.size() == 1U);
    auto const whole = play.moves(3).back();
    BOOST_TEST((seen[0].points.back() == whole.points.back()));
    BOOST_TEST(seen[0].ms < whole.ms - 900);
    auto who = play.state(2);
    play.world->remove(2);
    play.told.clear();
    play.enter(std::move(who));
    BOOST_TEST_REQUIRE(play.has(2, id::fear));
    BOOST_TEST(play.control() == std::vector<int>{0}, boost::test_tools::per_element());
    BOOST_TEST(world::is_driven(play.map(2), play.entity(2)));
}

// Around Northshire abbey, on the ground of the clients, when CM_REAL_CLIENT_DATA says where it is.
BOOST_DATA_TEST_CASE(on_the_ground_of_the_clients, each_version, version)
{
    auto const* const where = std::getenv("CM_REAL_CLIENT_DATA");
    std::array<std::uint32_t, 1> const maps{0};
    auto ground = where == nullptr ? terrain::Terrains{} : terrain::Terrains::open(paths::from_utf8(where), version, maps);
    if (ground.maps() == 0)
    {
        BOOST_TEST_MESSAGE("no terrain in CM_REAL_CLIENT_DATA: passed over");
        return;
    }
    Afraid play{version, std::move(ground)};
    auto const& terrain = *play.shared_tables->terrain(version);
    std::mt19937 engine{11};
    auto const dice = [&engine] { return static_cast<float>(engine() >> 8U) / static_cast<float>(1U << 24U); };
    std::vector<float> lengths;
    int nowhere = 0;
    for (int i = 0; i < 60; ++i)
    {
        auto const x = home_x + (dice() * 200) - 100;
        auto const y = home_y + (dice() * 200) - 100;
        auto const at = terrain.at(0, x, y, home_z + 40);
        if (at.ground != terrain::Ground::known || at.water)
            continue;
        play.type(3, std::format(".go {} {} {}", x, y, at.height));
        play.say(3, Opcode::MSG_MOVE_TELEPORT_ACK, client::write_teleport_ack({.guid = 3, .counter = client::read_teleport(play.heard(3, Opcode::MSG_MOVE_TELEPORT_ACK).back())->order.counter}, 0));
        play.map(3).registry().ctx().get<world::Dice>().roll = dice;
        play.told.clear();
        play.lay(id::fear, 3);
        auto const all = play.moves(3);
        BOOST_TEST_REQUIRE(!all.empty());
        if (all.size() < 2)
            ++nowhere;
        else
        {
            float length = 0;
            auto from = all[1].from;
            for (auto const& to : all[1].points)
            {
                length += std::hypot(to.x - from.x, to.y - from.y);
                BOOST_TEST(std::abs(terrain.at(0, to.x, to.y, to.z + 1).height - to.z) < 0.6F); // to a quarter of a yard each way, on a slope
                from = to;
            }
            lengths.push_back(length);
        }
        play.take(id::fear, 3);
    }
    std::ranges::sort(lengths);
    BOOST_TEST_REQUIRE(lengths.size() > 20U);
    BOOST_TEST_MESSAGE(std::format("{}: {} ways, {} nowhere; the shortest {:.1f} yards, half of them {:.1f}, the longest {:.1f}", link::to_string(version), lengths.size(), nowhere, lengths.front(),
        lengths.at(lengths.size() / 2), lengths.back()));
    BOOST_TEST(nowhere <= 5);
    BOOST_TEST(lengths.at(lengths.size() / 2) > 15.0F);
}

BOOST_AUTO_TEST_SUITE_END()
