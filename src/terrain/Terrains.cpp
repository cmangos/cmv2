// SPDX-License-Identifier: MIT
#include "terrain/Terrains.h"

#include "extract/manifest/Manifest.h"

#include <cm/paths/Paths.h>

#include <algorithm>
#include <charconv>
#include <format>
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
    std::set<std::uint32_t> wanted{maps.begin(), maps.end()};
    for (auto const& [file, mark] : manifest->files)
    {
        auto const id = map_of(file);
        if (!id || (!maps.empty() && wanted.erase(*id) == 0))
            continue;
        auto terrain = Terrain::open(root / std::string{link::to_string(version)} / cm::paths::from_utf8(file), version, *id);
        if (terrain)
            out.m_maps.emplace(*id, std::move(*terrain));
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

std::size_t Terrains::size() const noexcept
{
    std::size_t out = 0;
    for (auto const& [id, terrain] : m_maps)
        out += terrain.size();
    return out;
}

} // namespace cm::terrain
