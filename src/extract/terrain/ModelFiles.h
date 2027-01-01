// SPDX-License-Identifier: MIT
// What cm_extract reads in the client's models of the scenery, bounded: of a building (WMO, a file that lists its groups, then a file for
// each) and of an object (M2), what stops a body; of a building, its water too, and the objects it is furnished with. The same in the three
// versions, but for the place of the collision in an M2.
#pragma once

#include "extract/terrain/WorldFiles.h"
#include "terrain/SceneryFile.h"

#include <cm/bytes/Expected.h>
#include <cm/link/Expansion.h>

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace cm::extract
{

struct BuildingRoot
{
    // An object in a building, in the building's own yards.
    struct Object
    {
        std::string model; // the client's name of it
        std::array<float, 3> where{};
        std::array<float, 4> turned{0, 0, 0, 1}; // a quaternion: x, y, z, w
        float scale = 1;
        std::uint32_t set = 0; // which of its sets it is of: the first is always there, and the one a placement names
    };
    std::uint32_t groups = 0;
    std::uint32_t number = 0; // WMOAreaTable's
    bool liquid_types = false; // its groups name their water by LiquidType's number
    std::vector<Object> objects;
};
[[nodiscard]] cm::expected<BuildingRoot, std::string> read_building(std::span<const std::uint8_t> bytes);

struct BuildingGroup
{
    std::uint32_t number = 0; // WMOAreaTable's
    std::vector<std::uint16_t> objects; // of the building's: those that are in it
    terrain::ModelSource::Group group;
};
[[nodiscard]] cm::expected<BuildingGroup, std::string> read_building_group(std::span<const std::uint8_t> bytes, link::Expansion version,
    bool liquid_types, LiquidKinds const& kinds);

// No triangle: one passes through it.
[[nodiscard]] cm::expected<terrain::ModelSource, std::string> read_object(std::span<const std::uint8_t> bytes);
// The box its file says that what stops a body is in. The client asks it, not the triangles, whether a game object stops anybody.
[[nodiscard]] cm::expected<terrain::Box, std::string> read_object_box(std::span<const std::uint8_t> bytes);

// How the world's files turn what they place: degrees around y, then z, then x, of theirs.
[[nodiscard]] std::array<float, 4> turned_by(std::array<float, 3> const& degrees);

} // namespace cm::extract
