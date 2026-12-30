// SPDX-License-Identifier: MIT
#include "extract/terrain/Terrain.h"

#include "extract/images/Making.h"
#include "extract/manifest/Manifest.h"
#include "extract/terrain/Scenery.h"
#include "extract/terrain/WorldFiles.h"
#include "terrain/Terrain.h"
#include "terrain/TerrainFile.h"

#include <cm/paths/Paths.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <format>
#include <iterator>
#include <optional>
#include <set>
#include <system_error>
#include <utility>

namespace cm::extract
{

namespace
{

// What the tables of the client say of its world.
struct World
{
    struct Map
    {
        std::uint32_t id = 0;
        std::string name; // "Azeroth"
        std::uint32_t zone = 0;
        [[nodiscard]] std::string path() const { return "World\\Maps\\" + name + "\\" + name; }
        [[nodiscard]] std::string tile(std::uint32_t at) const
        {
            return std::format("{}_{}_{}.adt", path(), at % terrain::tiles_side, at / terrain::tiles_side);
        }
    };
    std::vector<Map> maps;
    std::map<std::uint16_t, std::uint16_t> zones; // of each area
    LiquidKinds liquids;
};

template <class T>
T of_version(link::Expansion version, T classic, T tbc, T wotlk)
{
    return version == link::Expansion::classic ? classic : version == link::Expansion::tbc ? tbc : wotlk;
}

std::string printable(std::string_view text)
{
    std::string out{text.substr(0, 128)};
    for (auto& c : out)
        if (c < 0x20 || c > 0x7E)
            c = '?';
    return out;
}

std::map<std::uint16_t, std::uint16_t> zones_of(Table const& areas)
{
    std::map<std::uint32_t, std::uint32_t> parents;
    for (std::uint32_t r = 0; r < areas.records(); ++r)
        parents.emplace(areas.u32(r, 0), areas.u32(r, 2));
    std::map<std::uint16_t, std::uint16_t> out;
    for (auto const& [area, parent] : parents)
    {
        auto zone = area;
        constexpr int deepest = 8; // more: they go round
        for (int i = 0; i < deepest; ++i)
        {
            auto const up = parents.find(zone);
            if (up == parents.end() || up->second == 0 || !parents.contains(up->second))
                break;
            zone = up->second;
        }
        if (area != 0 && area <= 0xFFFF && zone <= 0xFFFF)
            out.emplace(static_cast<std::uint16_t>(area), static_cast<std::uint16_t>(zone));
    }
    return out;
}

cm::expected<World, std::string> read_world(ClientFiles const& client)
{
    World out;
    auto const version = client.expansion();
    auto const maps = read_table(client, "Map", of_version(version, 168U, 500U, 264U));
    if (!maps)
        return cm::unexpected(maps.error());
    constexpr std::uint32_t max_maps = 1024; // 3.3.5a: 135
    if (maps->table.records() > max_maps)
        return cm::unexpected(std::format("DBFilesClient\\Map.dbc: damaged ({} maps)", maps->table.records()));
    std::set<std::uint32_t> seen;
    for (std::uint32_t r = 0; r < maps->table.records(); ++r)
    {
        auto const id = maps->table.u32(r, 0);
        if (!seen.insert(id).second)
            return cm::unexpected(std::format("DBFilesClient\\Map.dbc: damaged (the map {} comes twice)", id));
        out.maps.push_back({id, std::string{maps->table.string(r, 1)}, maps->table.u32(r, of_version(version, 19U, 27U, 22U))});
    }
    auto const areas = read_table(client, "AreaTable", of_version(version, 100U, 140U, 144U));
    if (!areas)
        return cm::unexpected(areas.error());
    out.zones = zones_of(areas->table);
    if (version == link::Expansion::wotlk)
    {
        auto const liquids = read_table(client, "LiquidType", 180);
        if (!liquids)
            return cm::unexpected(liquids.error());
        for (std::uint32_t r = 0; r < liquids->table.records(); ++r)
            if (auto const kind = liquids->table.u32(r, 3); kind <= std::to_underlying(terrain::Liquid::slime))
                out.liquids.emplace(liquids->table.u32(r, 0), static_cast<terrain::Liquid>(kind));
    }
    return out;
}

// Reads its tiles; writes its file, unless `file` is empty; what stands on it goes to `placed`.
Done make_map(PartContext const& context, World const& world, World::Map const& map, MapTiles const& tiles, std::string const& file, std::vector<Placed>& placed)
{
    std::vector<std::uint32_t> there;
    for (std::uint32_t t = 0; t < terrain::tile_count; ++t)
        if (tiles.tiles[t] && context.client.has(map.tile(t)))
            there.push_back(t);
    struct Made
    {
        terrain::Encoded tile;
        std::vector<Placed> placed;
    };
    std::vector<Made> made(there.size());
    std::atomic<std::size_t> unknown{0}; // chunks of an area AreaTable has not
    auto const read = [&](std::size_t i) -> Done {
        auto const name = map.tile(there[i]);
        auto const bytes = context.client.read(name);
        if (!bytes)
            return cm::unexpected(bytes.error());
        auto adt = read_adt(*bytes, context.client.expansion(), map.id, world.liquids);
        if (!adt)
            return cm::unexpected(printable(name) + ": " + adt.error());
        for (std::size_t c = 0; c < terrain::chunk_count; ++c)
        {
            auto const area = adt->areas[c];
            if (area <= 0xFFFF && world.zones.contains(static_cast<std::uint16_t>(area)))
                adt->tile.areas[c] = static_cast<std::uint16_t>(area);
            else if (area != 0)
                ++unknown;
        }
        made[i].placed = std::move(adt->placed);
        if (!file.empty())
            made[i].tile = encode(adt->tile);
        return {};
    };
    if (auto done = share(context, there.size(), read); !done)
        return done;

    // What is on several tiles is in the file of each of them.
    placed = tiles.placed;
    for (auto& tile : made)
        std::ranges::move(tile.placed, std::back_inserter(placed));
    std::ranges::stable_sort(placed); // 0 and -0 are equal, and are not the same bytes
    auto const same = std::ranges::unique(placed);
    placed.erase(same.begin(), same.end());
    if (file.empty())
        return {};
    terrain::TerrainFile out{context.client.expansion(), map.id, map.zone, tiles.one_building};
    std::vector<terrain::Box> buildings;
    for (std::size_t i = 0; i < there.size(); ++i)
        out.tile(there[i] / terrain::tiles_side, there[i] % terrain::tiles_side, std::move(made[i].tile));
    for (auto const& one : placed)
        if (one.building)
            buildings.push_back(one.box);
    out.buildings(buildings);
    auto const path = context.dir / cm::paths::from_utf8(file);
    if (auto written = write_file(path, out.bytes(world.zones)); !written)
        return written;
    // What the server will do with it.
    if (auto const back = terrain::Terrain::open(path, context.client.expansion(), map.id); !back)
        return cm::unexpected(back.error());
    if (context.say && !there.empty())
        context.say(std::format("map {} ({}), {} tiles{}", map.id, printable(map.name), there.size(),
                                unknown == 0 ? "" : std::format("; {} chunks are of an area AreaTable has not: none", unknown.load())));
    return {};
}

} // namespace

PartResult make_terrain(PartContext const& context)
{
    auto const fail = [](std::string const& what) { return cm::unexpected(what); };
    auto const& client = context.client;
    auto const world = read_world(client);
    if (!world)
        return fail(world.error());
    std::error_code error;
    std::filesystem::create_directories(context.dir / std::string{parts::terrain.place}, error);
    if (error)
        return fail(cm::paths::to_utf8(context.dir) + ": " + error.message());

    auto const in_place = [](std::string_view name) { return std::format("{}/{}", parts::terrain.place, name); };
    auto const made = [&](std::string const& file) { return context.made && context.made(file); };
    // The scenery is made at once, the models then where they stand: a run that was cut makes all of it again.
    bool scenery = !made(in_place(terrain::models_file));
    for (auto const& map : world->maps)
        scenery = scenery || (!map.name.empty() && client.has(map.path() + ".wdt") && !made(in_place(terrain::scenery_name(map.id))));
    std::vector<MapScenery> sceneries;
    std::vector<std::string> files;
    std::vector<std::string> without;
    std::set<std::uint32_t> with_ground;
    for (auto const& map : world->maps)
    {
        auto const wdt = map.path() + ".wdt";
        if (map.name.empty() || !client.has(wdt))
        {
            without.push_back(std::format("{} {}", map.id, printable(map.name)));
            continue;
        }
        auto const bytes = client.read(wdt);
        if (!bytes)
            return fail(bytes.error());
        auto const tiles = read_wdt(*bytes);
        if (!tiles)
            return fail(printable(wdt) + ": " + tiles.error());
        if (tiles->tiles.any())
            with_ground.insert(map.id);
        std::size_t lacking = 0;
        for (std::uint32_t t = 0; t < terrain::tile_count; ++t)
            lacking += tiles->tiles[t] && !client.has(map.tile(t)) ? 1 : 0;
        if (lacking != 0 && context.note)
            context.note(std::format("terrain: map {} ({}): {} tiles of {} are not in the client", map.id, printable(map.name), lacking,
                                     tiles->tiles.count()));
        auto file = in_place(terrain::file_name(map.id));
        bool const again = !made(file);
        if (again || scenery)
        {
            auto& its = sceneries.emplace_back(map.id);
            if (auto const done = make_map(context, *world, map, *tiles, again ? file : std::string{}, its.placed); !done)
                return fail(done.error());
            if (again && context.done)
                context.done(file);
        }
        files.push_back(std::move(file));
        files.push_back(in_place(terrain::scenery_name(map.id)));
    }
    if (!without.empty() && context.note)
        context.note(std::format("terrain: {} maps the client names without having their files: {}", without.size(), some_of(without)));
    for (std::uint32_t const continent : {0U, 1U})
        if (!with_ground.contains(continent))
            return fail(std::format("the client has none for the map {}: it is incomplete", continent));
    files.push_back(in_place(terrain::models_file));
    if (scenery)
        if (auto const done = make_scenery(context, world->liquids, world->zones, std::move(sceneries)); !done)
            return fail(done.error());
    return files;
}

} // namespace cm::extract
