// SPDX-License-Identifier: MIT
// A wall between who casts and whom it casts on, in the three versions.
#include "map/tests/SpellsPlay.h"

#include "terrain/SceneryFile.h"
#include "terrain/TerrainFile.h"

using namespace cm;
using namespace cm::map;
using namespace cm::map::test;
using spells::CastResult;

namespace
{

// The map 0 with nothing on it but a wall of 4 yards, 2.5 yards beside where the first player stands, as wide as it is given.
terrain::Terrains walled(Expansion version, float half_width)
{
    terrain::ModelSource wall;
    wall.building = true;
    auto& group = wall.groups.emplace_back();
    group.vertices = {{0, -half_width, -1}, {0, half_width, -1}, {0, half_width, 3}, {0, -half_width, 3}};
    group.triangles = {{{0, 1, 2}, false}, {{0, 2, 3}, false}};
    auto const models = terrain::models_bytes(version, {encode(wall)});
    terrain::Placement one{.where = {home_x + 2.5F, home_y, home_z}, .box = {}, .model = 0};
    one.box = box_of(one, wall.box().value());
    auto ground = terrain::Terrain::parse(terrain::TerrainFile{version, 0}.bytes(), version, 0).value();
    auto its = std::make_shared<terrain::Models const>(terrain::Models::parse(models, version).value());
    ground.set_scenery(terrain::Scenery::parse(terrain::scenery_bytes(version, 0, terrain::print_of(models), {&one, 1}, {}), version, 0, std::move(its)).value());
    terrain::Terrains out;
    out.add(0, std::move(ground));
    return out;
}

} // namespace

BOOST_AUTO_TEST_SUITE(the_line_of_sight)

BOOST_DATA_TEST_CASE(a_wall_between_two_players, each_version, version)
{
    Play play{version};
    play.enter(1, priest, {id::lesser_heal, id::fortitude});
    play.enter(2, warrior, {}, 10, home_x + 5);
    play.turn(2);
    auto const refused = [&](std::uint32_t what, Guid on) {
        play.told.clear();
        play.cast(1, what, on);
        auto const why = play.names(1) == "SMSG_CAST_RESULT" ? play.refused(1) : -1;
        play.wait(3000ms); // to its end, and what it asks between two
        return why;
    };
    auto const blocked = play.number(CastResult::line_of_sight);
    BOOST_TEST(refused(id::fortitude, 2) == -1); // nothing is known of the ground: it goes
    play.shared_tables->set_terrain(version, walled(version, 5));
    BOOST_TEST(refused(id::fortitude, 2) == blocked);
    BOOST_TEST(refused(id::lesser_heal, 2) == blocked);
    BOOST_TEST(refused(id::fortitude, 1) == -1); // oneself is always seen
    play.shared_tables->set_terrain(version, walled(version, 0.01F)); // a post, and they are not behind it
    play.move(2, home_x + 2);
    play.turn(2);
    BOOST_TEST(refused(id::fortitude, 2) == -1);
}

BOOST_AUTO_TEST_SUITE_END()
