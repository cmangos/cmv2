// SPDX-License-Identifier: MIT
// A building or an object of the client by its name, whole: its file, and those of its groups (ModelFiles.h reads each).
#pragma once

#include "extract/client/ClientFiles.h"
#include "extract/terrain/ModelFiles.h"

namespace cm::extract
{

// The client's tables name an object as it was before the client was packed (.mdx, .mdl).
[[nodiscard]] std::string file_of(std::string const& model);

struct WholeBuilding
{
    std::uint32_t number = 0; // WMOAreaTable's
    std::vector<std::uint32_t> groups; // their numbers
    std::vector<BuildingRoot::Object> objects; // those that are in one of its groups
    terrain::ModelSource source; // all its groups, those that stop nobody too
};
[[nodiscard]] cm::expected<WholeBuilding, std::string> read_whole_building(ClientFiles const& client, std::string const& name, LiquidKinds const& kinds);

struct WholeObject
{
    terrain::ModelSource source;
    cm::expected<terrain::Box, std::string> box; // read_object_box()
};
[[nodiscard]] cm::expected<WholeObject, std::string> read_whole_object(ClientFiles const& client, std::string const& name);

// What LiquidType says; empty where the client's version does not need it.
[[nodiscard]] cm::expected<LiquidKinds, std::string> liquid_kinds(ClientFiles const& client);

} // namespace cm::extract
