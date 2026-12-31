// SPDX-License-Identifier: MIT
// A ground with one wall on it.
#pragma once

#include "map/tests/SpellsPlay.h"

#include "terrain/SceneryFile.h"
#include "terrain/TerrainFile.h"

namespace cm::map::test
{

// The map 0 with nothing on it but a wall of 4 yards, 2.5 yards beside where the first player stands, as wide as it is given.
inline terrain::Terrains walled(Expansion version, float half_width)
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

} // namespace cm::map::test
