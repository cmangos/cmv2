// SPDX-License-Identifier: MIT
#include "terrain/Terrains.h"

#include "extract/manifest/Manifest.h"

#include <cm/paths/Paths.h>

#include <algorithm>
#include <charconv>
#include <format>
#include <memory>
#include <optional>
#include <set>
#include <string_view>
#include <utility>

namespace cm::terrain
{

namespace
{

// "terrain/530.cmt"
std::optional<std::uint32_t> map_of(std::string_view file)
{
    auto const name = file.substr(file.rfind('/') + 1);
    std::uint32_t map = 0;
    auto const [end, error] = std::from_chars(name.data(), name.data() + name.size(), map);
    return error == std::errc{} && std::string_view{end, name.data() + name.size()} == ".cmt" ? std::optional{map} : std::nullopt;
}

} // namespace

Terrains Terrains::open(std::filesystem::path const& root, link::Expansion version, std::span<const std::uint32_t> maps)
{
    constexpr auto part = extract::parts::terrain;
    constexpr std::string_view without = "the ground, the water and the areas are not known";
    Terrains out;
    auto const manifest = extract::find_part(root, version, part);
    if (!manifest)
    {
        out.m_said.push_back(std::format("no terrain, {}: {}", without, manifest.error()));
        return out;
    }
    auto const folder = root / std::string{link::to_string(version)};
    constexpr std::string_view blind = "one sees through the walls and the floors are not known";
    std::optional<std::shared_ptr<Models const>> models;
    if (auto read = Models::open(folder / std::string{part.place} / std::string{models_file}, version))
    {
        models = std::make_shared<Models const>(std::move(*read));
        out.m_models = (*models)->size();
    }
    else
        out.m_said.push_back(std::format("no buildings, {}: {}. To make them again: {}", blind, read.error(), extract::command_for(root, version, part)));
    std::set<std::uint32_t> wanted{maps.begin(), maps.end()};
    for (auto const& [file, mark] : manifest->files)
    {
        auto const id = map_of(file);
        if (!id || (!maps.empty() && wanted.erase(*id) == 0))
            continue;
        auto terrain = Terrain::open(folder / cm::paths::from_utf8(file), version, *id);
        if (terrain)
        {
            if (models)
            {
                if (auto scenery = Scenery::open(folder / std::string{part.place} / scenery_name(*id), version, *id, *models))
                    terrain->set_scenery(std::move(*scenery));
                else
                    out.m_said.push_back(std::format("no buildings for the map {}, there {}: {}. To make them again: {}", *id, blind, scenery.error(),
                                                     extract::command_for(root, version, part)));
            }
            out.m_maps.emplace(*id, std::move(*terrain));
        }
        else
            out.m_said.push_back(std::format("no terrain for the map {}, there {}: {}. To make it again: {}", *id, without, terrain.error(),
                                             extract::command_for(root, version, part)));
    }
    if (!maps.empty())
        for (auto const id : wanted)
            out.m_said.push_back(std::format("no terrain for the map {}, there {}: the client it was made from has none", id, without));
    return out;
}

Terrain const* Terrains::map(std::uint32_t id) const noexcept
{
    auto const found = m_maps.find(id);
    return found != m_maps.end() ? &found->second : nullptr;
}

Place Terrains::at(std::uint32_t map, float x, float y, float z) const noexcept
{
    auto const* const terrain = this->map(map);
    return terrain != nullptr ? terrain->at(x, y, z) : Place{};
}

bool Terrains::sees(std::uint32_t map, Vec const& from, Vec const& to) const noexcept
{
    auto const* const terrain = this->map(map);
    return terrain == nullptr || terrain->sees(from, to);
}

std::size_t Terrains::size() const noexcept
{
    std::size_t out = m_models;
    for (auto const& [id, terrain] : m_maps)
        out += terrain.size() + (terrain.scenery() != nullptr ? terrain.scenery()->size() : 0);
    return out;
}

} // namespace cm::terrain
