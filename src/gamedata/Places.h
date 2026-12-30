// SPDX-License-Identifier: MIT
// The maps of one version, and the places of the world that have a name: those of its flight masters and of its graveyards, as the client's
// data give them, in all the languages there are.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/link/Expansion.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cm::gamedata
{

class Places
{
public:
    enum class Kind : std::uint8_t
    {
        none,     // no map of this number a player could stand on: its client would crash
        world,    // one for everybody
        instance, // a dungeon, a raid, a battleground, an arena: a copy for each group
    };
    struct Named
    {
        std::string name; // "Booty Bay, Stranglethorn"
        std::uint32_t map = 0;
        float x = 0;
        float y = 0;
        float z = 0;
        bool flight_master = false; // else a graveyard
    };
    struct Map
    {
        Kind kind = Kind::none;
        std::uint32_t zone = 0; // the only one it has, for some; 0: its client says
    };

    // Without the client's data: the continents, and no name.
    explicit Places(link::Expansion version);
    explicit Places(std::map<std::uint32_t, Map> maps, std::vector<Named> named) : m_maps(std::move(maps)), m_named(std::move(named)) {}
    // Slow: all the languages.
    [[nodiscard]] static cm::expected<Places, std::string> read(std::filesystem::path const& client_data, link::Expansion version);

    [[nodiscard]] Map map(std::uint32_t id) const;
    [[nodiscard]] std::vector<Named> const& named() const noexcept { return m_named; }
    // Those a text stands for, whatever its case: those named so, in full or in one part ("booty bay"); else those that begin with it, as a
    // whole or in one part; else those that have it anywhere. Each time the flight masters, and the graveyards only when there is none of them:
    // "stormwind" is the city, not the graveyard at its gates. The one named so in full before the others. Of several of the same name, one.
    [[nodiscard]] std::vector<Named const*> find(std::string_view text) const;

private:
    std::map<std::uint32_t, Map> m_maps;
    std::vector<Named> m_named; // in the order they are looked at
};

} // namespace cm::gamedata
