// SPDX-License-Identifier: MIT
// Writes the models (Models.h) and the scenery of a map (Scenery.h), for cm_extract. The same things give the same bytes.
#pragma once

#include "terrain/Scenery.h"

#include <map>

namespace cm::terrain
{

struct ModelSource
{
    struct Triangle
    {
        std::array<std::uint16_t, 3> corners{}; // of the vertices of its group; it faces where they turn to the left
        bool see_through = false;
        bool never_drawn = false; // a wall of a building that the client does not draw
    };
    struct Water
    {
        Liquid kind = Liquid::water;
        std::uint16_t type = 0; // LiquidType's number
        bool everywhere = false; // in all the group, up to `level`
        float level = 0;
        std::uint16_t columns = 0; // of squares, along x
        std::uint16_t rows = 0;
        float x = 0; // its first corner
        float y = 0;
        std::vector<float> levels = {}; // (columns + 1) x (rows + 1)
        std::vector<bool> squares = {}; // columns x rows: those that have it
    };
    struct Group
    {
        std::uint32_t flags = 0;
        Box box;
        std::vector<std::array<float, 3>> vertices = {}; // those no triangle has are left out
        std::vector<Triangle> triangles = {};
        std::optional<Water> water = {};
    };
    bool building = false;
    std::vector<Group> groups;

    // What its triangles and its waters are in; none: it has none, and nobody would ever ask for it.
    [[nodiscard]] std::optional<Box> box() const;
};
// Finite numbers, corners among the vertices, max_groups groups at most. Slow: one thread each.
[[nodiscard]] std::vector<std::uint8_t> encode(ModelSource const& model);

// What encode() gave, in the order the placements know them by.
[[nodiscard]] std::vector<std::uint8_t> models_bytes(link::Expansion expansion, std::vector<std::vector<std::uint8_t>> models);
[[nodiscard]] std::uint32_t print_of(std::span<const std::uint8_t> models) noexcept;

// The box of something, once it stands there.
[[nodiscard]] Box box_of(Placement const& placement, Box const& of);

// `areas`: what `Placement::areas` tells the first of.
[[nodiscard]] std::vector<std::uint8_t> scenery_bytes(link::Expansion expansion, std::uint32_t map, std::uint32_t models_print,
    std::span<const Placement> placements, std::span<const RoomArea> areas);

} // namespace cm::terrain
