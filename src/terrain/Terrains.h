// SPDX-License-Identifier: MIT
// The terrain of the maps of one version of the game, as cm_extract wrote them, for a server. It opens what is there and
// good; what lacks or is damaged is said, with what to type, and the server runs without it: there, nothing is known.
//
//     auto const terrains = terrain::Terrains::open("data/client", link::Expansion::wotlk);
//     for (auto const& line : terrains.said())
//         log.warning("{}", line);
//     auto const at = terrains.at(571, x, y, z);
#pragma once

#include "terrain/Terrain.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace cm::terrain
{

class Terrains
{
public:
    // `maps`: only these; empty: all there are. Slow: each file is read once, to be checked.
    [[nodiscard]] static Terrains open(std::filesystem::path const& root, link::Expansion version, std::span<const std::uint32_t> maps = {});

    void add(std::uint32_t map, Terrain terrain) { m_maps.insert_or_assign(map, std::move(terrain)); }
    [[nodiscard]] Terrain const* map(std::uint32_t id) const noexcept; // null: none
    // Ground::none, no water and no area where there is no terrain.
    [[nodiscard]] Place at(std::uint32_t map, float x, float y, float z) const noexcept;

    // Neither the ground nor a building is between them, as far as is known: true where there is no terrain.
    [[nodiscard]] bool sees(std::uint32_t map, Vec const& from, Vec const& to) const noexcept;
    [[nodiscard]] std::size_t maps() const noexcept { return m_maps.size(); }
    [[nodiscard]] std::size_t size() const noexcept; // bytes, of their files
    // What lacks or is damaged, a sentence each, for the log.
    [[nodiscard]] std::vector<std::string> const& said() const noexcept { return m_said; }

private:
    std::map<std::uint32_t, Terrain> m_maps;
    std::size_t m_models = 0; // bytes
    std::vector<std::string> m_said;
};

} // namespace cm::terrain
