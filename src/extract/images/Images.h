// SPDX-License-Identifier: MIT
// The client's pictures, for the administration page: its icons, and its painted maps. They are Blizzard's: made from the
// user's own client, for the user alone, never to be given with the server.
#pragma once

#include "extract/Part.h"

#include <cstdint>

namespace cm::extract
{

struct IconOptions
{
    double scale = 1.0;         // of the client's own size, 0.05 to 1
    std::uint32_t colors = 256; // of an opaque one, 2 to 256; 0: all of them
};

// icons/<name>.png: the icons of the spells and of the items. The name is that of the client's file, lower case, without its
// directory; what is not a letter, a digit, '-' or '_' becomes '_'.
// icons/player_race_<race>_<0: male, 1: female>.png, icons/player_class_<class>.png: those of the screen where a character is made, by
// their numbers in the client.
// icons/index.json: {"icons": [{"name", "image", "width", "height", "source"}]}, `source` being the client's file.
[[nodiscard]] PartResult make_icons(PartContext const& context);
[[nodiscard]] PartResult make_icons(PartContext const& context, IconOptions const& options);

struct WorldMapOptions
{
    double scale = 0.5;         // of the client's own size (1002 x 668), 0.05 to 1
    std::uint32_t colors = 256; // 2 to 256; 0: all of them
};

// worldmap/<id>.png: a map as the client shows it once all explored, by its number in the client; <id>_f<floor>.png, the
// other floors of a dungeon.
// worldmap/index.json: {"maps": [{"id", "map", "area", "name", "floor", "shown", "image", "width", "height", "world",
// "to_pixel"}]}:
//   map, area   the map of the world it is of, and the area (0: a whole continent)
//   floor       0: the surface, or a dungeon without floors
//   shown       whether the client itself shows it; it has a few others, whose `world` may be wrong
//   world       {"min_x", "max_x", "min_y", "max_y"}: what it shows, in the world's coordinates
//   to_pixel    {"x": {"scale", "offset"}, "y": {"scale", "offset"}}: a point of the world is on the picture at
//               x = world y * x.scale + x.offset, y = world x * y.scale + y.offset
// `world` and `to_pixel` are null when the client does not say what the map shows.
//
// And, for each continent of which the client says it, whose land is whose:
// "grids": [{"map", "side", "size", "runs"}]:
//   side, size  side x side squares, each `size` yards wide, by rows from the north, each row from the west; the middle of the
//               world, x = y = 0, is the middle of the grid
//   runs        [area, count, area, count...]: the area of each square, those that follow each other and have the same together;
//               0: none (the sea)
[[nodiscard]] PartResult make_world_maps(PartContext const& context);
[[nodiscard]] PartResult make_world_maps(PartContext const& context, WorldMapOptions const& options);

} // namespace cm::extract
