// SPDX-License-Identifier: MIT
#include "gamedata/Places.h"

#include "gamedata/ClientData.h"

#include <cm/link/Text.h>

#include <algorithm>
#include <array>
#include <set>
#include <tuple>
#include <utility>

namespace cm::gamedata
{

namespace
{

using link::Expansion;

struct MapRow
{
    std::uint32_t id = 0;
    std::uint32_t kind = 0; // 0: the world
    std::uint32_t zone = 0;
    std::string_view directory{};

    static constexpr auto table()
    {
        return describe("dbc_map", column<&MapRow::kind>("InstanceType"), column<&MapRow::zone>("AreaTableID").nullable(),
            column<&MapRow::directory>("Directory"));
    }
};

struct AreaRow
{
    std::uint32_t id = 0;
    std::uint32_t map = 0;

    static constexpr auto table() { return describe("dbc_area_table", column<&AreaRow::map>("ContinentID")); }
};

struct Graveyard
{
    std::uint32_t id = 0;
    std::uint32_t map = 0;
    std::array<float, 3> at{};
    std::string_view name{};

    static constexpr auto table()
    {
        return describe("dbc_world_safe_locs", column<&Graveyard::map>("Continent"), column<&Graveyard::at>("Loc"),
            column<&Graveyard::name>("AreaName_lang"));
    }
};

struct FlightMaster
{
    std::uint32_t id = 0;
    std::uint32_t map = 0;
    std::array<float, 3> at{};
    std::array<std::uint32_t, 2> mounts{}; // of the two sides; none: the end of a ship's way, of a quest's flight
    std::string_view name{};

    static constexpr auto table()
    {
        return describe("dbc_taxi_nodes", column<&FlightMaster::map>("ContinentID"), column<&FlightMaster::at>("Pos"),
            column<&FlightMaster::mounts>("MountCreatureID"), column<&FlightMaster::name>("Name_lang"));
    }
};

std::string_view trimmed(std::string_view text)
{
    auto const first = std::min(text.find_first_not_of(' '), text.size());
    text.remove_prefix(first);
    return text.substr(0, text.find_last_not_of(' ') + 1);
}

// How well a name, in small letters, answers a text: 0 the best, 4 not at all.
unsigned rank(std::string_view name, std::string_view text)
{
    constexpr unsigned not_at_all = 4;
    if (name == text)
        return 0;
    auto out = name.contains(text) ? 3U : not_at_all;
    for (auto left = name; !left.empty();)
    {
        auto const comma = std::min(left.find(','), left.size());
        auto const part = trimmed(left.substr(0, comma));
        left.remove_prefix(std::min(comma + 1, left.size()));
        if (part == text)
            return 1;
        if (part.starts_with(text))
            out = 2;
    }
    return name.starts_with(text) ? std::min(out, 2U) : out;
}

} // namespace

Places::Places(Expansion version)
{
    for (auto const id : {0U, 1U})
        m_maps[id].kind = Kind::world;
    if (version >= Expansion::tbc)
        m_maps[530].kind = Kind::world;
    if (version >= Expansion::wotlk)
        for (auto const id : {571U, 609U}) // where the death knights begin
            m_maps[id].kind = Kind::world;
}

cm::expected<Places, std::string> Places::read(std::filesystem::path const& client_data, Expansion version)
{
    std::map<std::uint32_t, Map> maps;
    std::vector<Named> named;
    std::vector<std::string> locales{"enUS"};
    std::set<std::pair<std::string, bool>> known; // the same name in two languages
    for (std::size_t i = 0; i < locales.size(); ++i)
    {
        auto client = ClientData::open(client_data, version, locales[i]);
        if (!client)
            return cm::unexpected(client.error());
        if (i == 0)
        {
            locales.assign(client->languages().begin(), client->languages().end());
            auto const rows = client->read<MapRow>();
            auto const areas = client->read<AreaRow>();
            if (!rows || !areas)
                return cm::unexpected(rows ? areas.error() : rows.error());
            // The client's table has old tests and the inside of ships too, that it has no ground for.
            std::set<std::uint32_t> with_areas;
            for (auto const& row : areas->rows())
                with_areas.insert(row.map);
            for (auto const& row : rows->rows())
                if (row.kind != 0)
                    maps[row.id] = {.kind = Kind::instance, .zone = row.zone};
                else if (with_areas.contains(row.id) && !row.directory.starts_with("Transport"))
                    maps[row.id] = {.kind = Kind::world, .zone = row.zone};
        }
        auto const masters = client->read<FlightMaster>();
        auto const graveyards = client->read<Graveyard>();
        if (!masters || !graveyards)
            return cm::unexpected(masters ? graveyards.error() : masters.error());
        auto const add = [&](auto const& row, bool flight_master) {
            auto const on = maps.find(row.map);
            auto name = link::sanitize_text(trimmed(row.name), 100);
            if (on != maps.end() && on->second.kind == Kind::world && !name.empty() && known.emplace(name, flight_master).second)
                named.push_back({.name = std::move(name), .map = row.map, .x = row.at[0], .y = row.at[1], .z = row.at[2], .flight_master = flight_master});
        };
        for (auto const& row : masters->rows())
            if (row.mounts[0] != 0 || row.mounts[1] != 0)
                add(row, true);
        for (auto const& row : graveyards->rows())
            add(row, false);
    }
    return Places{std::move(maps), std::move(named)};
}

Places::Map Places::map(std::uint32_t id) const
{
    auto const at = m_maps.find(id);
    return at == m_maps.end() ? Map{} : at->second;
}

std::vector<Places::Named const*> Places::find(std::string_view text) const
{
    auto const wanted = link::fold_case(trimmed(text));
    std::vector<Named const*> out;
    if (wanted.empty())
        return out;
    auto best = std::tuple{4U, false, 0U};
    for (auto const& one : m_named)
    {
        auto const how = rank(link::fold_case(one.name), wanted);
        std::tuple const its{std::max(how, 1U), !one.flight_master, how};
        if (how == 4 || its > best)
            continue;
        if (its < best)
            out.clear();
        best = its;
        if (std::ranges::none_of(out, [&](Named const* other) { return other->name == one.name; }))
            out.push_back(&one);
    }
    return out;
}

} // namespace cm::gamedata
