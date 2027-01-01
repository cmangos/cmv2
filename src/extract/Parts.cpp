// SPDX-License-Identifier: MIT
#include "extract/Parts.h"

#include "extract/db/Database.h"
#include "extract/images/Images.h"
#include "extract/terrain/Objects.h"
#include "extract/terrain/Terrain.h"

namespace cm::extract
{

std::span<const Part> all_parts()
{
    static std::vector<Part> const all{
        {parts::database, make_database},
        {parts::icons, [](PartContext const& context) { return make_icons(context); }},
        {parts::maps, [](PartContext const& context) { return make_world_maps(context); }},
        {parts::terrain, make_terrain},
        {parts::objects, make_objects},
    };
    return all;
}

} // namespace cm::extract
