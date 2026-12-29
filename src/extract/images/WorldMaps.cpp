// SPDX-License-Identifier: MIT
#include "extract/images/Blp.h"
#include "extract/images/Images.h"
#include "extract/images/Making.h"

#include <cm/paths/Paths.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <format>
#include <map>
#include <system_error>
#include <utility>

namespace cm::extract
{

namespace
{

// A map is painted on 4 x 3 tiles, of which the client shows the top left corner.
constexpr std::uint32_t tile = 256;
constexpr std::uint32_t tiles_wide = 4;
constexpr std::uint32_t tiles_high = 3;
constexpr std::uint32_t shown_width = 1002;
constexpr std::uint32_t shown_height = 668;
constexpr std::uint32_t max_floors = 16; // the client's dungeons have 8 at most

// What a map shows. The world's x grows to the north, its y to the west: on the picture, up and to the left.
struct Bounds
{
    double left = 0; // world y
    double right = 0;
    double top = 0; // world x
    double bottom = 0;

    [[nodiscard]] bool known() const
    {
        return std::isfinite(left) && std::isfinite(right) && std::isfinite(top) && std::isfinite(bottom) && left != right &&
               top != bottom;
    }
};

// A part of a map that the client shows once explored.
struct Overlay
{
    std::string name;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::int32_t x = 0;
    std::int32_t y = 0;
};

struct Painted
{
    std::uint32_t id = 0;
    std::uint32_t map = 0;
    std::uint32_t area = 0;
    std::string name; // of its directory in the client, and of its tiles
    std::uint32_t floor = 0;
    Bounds bounds;
    bool shown = true; // by the client: it has others, left there and never shown
    bool terrain = false; // a dungeon whose surface is shown with its floors
    std::string file; // without its extension
};

std::string directory_of(std::string const& name)
{
    return "Interface\\WorldMap\\" + name + "\\";
}

// The tiles of a floor: Name1.blp to Name12.blp; Name2_1.blp... for the second floor.
std::string tile_of(Painted const& map, std::uint32_t number)
{
    return directory_of(map.name) + map.name + (map.floor == 0 ? "" : std::format("{}_", map.floor)) +
           std::format("{}.blp", number);
}

double real(Table const& table, std::uint32_t record, std::uint32_t word)
{
    return static_cast<double>(std::bit_cast<float>(table.u32(record, word)));
}

// What the floors of the dungeons show, by map and floor: only 3.3.5a has them.
using Floors = std::map<std::pair<std::uint32_t, std::uint32_t>, Bounds>;
cm::expected<Floors, std::string> read_floors(ClientFiles const& client)
{
    Floors out;
    if (client.expansion() != link::Expansion::wotlk)
        return out;
    auto const read = read_table(client, "DungeonMap", 32);
    if (!read)
        return cm::unexpected(read.error());
    auto const& table = read->table;
    for (std::uint32_t i = 0; i < table.records(); ++i)
    {
        Bounds const bounds{real(table, i, 4), real(table, i, 3), real(table, i, 6), real(table, i, 5)};
        if (bounds.known())
            out.try_emplace({table.u32(i, 1), table.u32(i, 2)}, bounds);
    }
    return out;
}

std::map<std::uint32_t, std::vector<Overlay>> read_overlays(Table const& table)
{
    std::map<std::uint32_t, std::map<std::uint32_t, Overlay>> by_id; // laid in the order of their numbers
    for (std::uint32_t i = 0; i < table.records(); ++i)
        by_id[table.u32(i, 1)].try_emplace(table.u32(i, 0),
                                           Overlay{std::string{table.string(i, 8)}, table.u32(i, 9), table.u32(i, 10),
                                                   std::bit_cast<std::int32_t>(table.u32(i, 11)),
                                                   std::bit_cast<std::int32_t>(table.u32(i, 12))});
    std::map<std::uint32_t, std::vector<Overlay>> out;
    for (auto& [map, overlays] : by_id)
        for (auto& [id, overlay] : overlays)
            // One without a name shows nothing: it only tells an area. One larger than a map is damaged.
            if (!overlay.name.empty() && overlay.width <= tiles_wide * tile && overlay.height <= tiles_high * tile)
                out[map].push_back(std::move(overlay));
    return out;
}

std::string described(Painted const& map, Image const& image)
{
    std::string world = "null";
    std::string to_pixel = "null";
    auto const& b = map.bounds;
    if (b.known())
    {
        auto const x = static_cast<double>(image.width) / (b.right - b.left);
        auto const y = static_cast<double>(image.height) / (b.bottom - b.top);
        if (std::isfinite(x) && std::isfinite(y) && std::isfinite(x * b.left) && std::isfinite(y * b.top))
        {
            world = std::format(R"({{"min_x":{},"max_x":{},"min_y":{},"max_y":{}}})", std::min(b.top, b.bottom),
                                std::max(b.top, b.bottom), std::min(b.left, b.right), std::max(b.left, b.right));
            to_pixel = std::format(R"({{"x":{{"scale":{},"offset":{}}},"y":{{"scale":{},"offset":{}}}}})", x, -x * b.left, y,
                                   -y * b.top);
        }
    }
    return std::format(R"({{"id":{},"map":{},"area":{},"name":{},"floor":{},"shown":{},"image":{},"width":{},"height":{},"world":{},"to_pixel":{}}})",
                       map.id, map.map, map.area, json_text(map.name), map.floor, map.shown, json_text(map.file + ".png"), image.width,
                       image.height, world, to_pixel);
}

// Whose land is whose, on a continent: the client looks there for the zone its player points at.
constexpr std::uint32_t grid_side = 128;
constexpr double grid_size = 100.0 / 3 * 1024 / grid_side; // the world is 1024 pieces of 33 yards wide
constexpr std::uint32_t max_area = 0xFFFF;                 // over it, damaged: the client's own files have some

std::string grid_of(ClientFiles const& client, Painted const& continent)
{
    auto const name = "Interface\\WorldMap\\" + continent.name + ".zmp";
    auto const bytes = client.has(name) ? client.read(name) : cm::unexpected(name);
    if (!bytes || bytes->size() != std::size_t{4} * grid_side * grid_side)
        return {};
    std::string runs;
    std::uint32_t last = 0;
    std::uint32_t count = 0;
    bool any = false;
    auto const put = [&] {
        if (count != 0)
            runs += std::format("{}{},{}", runs.empty() ? "" : ",", last, count);
    };
    for (std::size_t i = 0; i < bytes->size(); i += 4)
    {
        std::uint32_t area = 0;
        for (std::size_t b = 0; b < 4; ++b)
            area |= std::uint32_t{(*bytes)[i + b]} << (8 * b);
        area = area <= max_area ? area : 0;
        any = any || area != 0;
        if (area != last)
        {
            put();
            last = area;
            count = 0;
        }
        ++count;
    }
    put();
    return any ? std::format(R"({{"map":{},"side":{},"size":{},"runs":[{}]}})", continent.map, grid_side, grid_size, runs) : std::string{};
}

struct Made
{
    std::string entry; // of the index; empty: not made
    std::vector<std::string> missing;
};

} // namespace

PartResult make_world_maps(PartContext const& context)
{
    return make_world_maps(context, WorldMapOptions{});
}

PartResult make_world_maps(PartContext const& context, WorldMapOptions const& options)
{
    if (auto checked = check_options(options.scale, options.colors); !checked)
        return cm::unexpected(std::move(checked.error()));
    auto const fail = [](std::string const& what) { return cm::unexpected("world maps: " + what); };
    auto const& client = context.client;
    if (auto const checked = check_pictures(client); !checked)
        return fail(checked.error());

    auto const area_size = [&]() -> std::uint32_t {
        switch (client.expansion())
        {
        case link::Expansion::classic: return 32;
        case link::Expansion::tbc: return 36;
        case link::Expansion::wotlk: break;
        }
        return 44;
    }();
    auto const areas = read_table(client, "WorldMapArea", area_size);
    if (!areas)
        return fail(areas.error());
    auto const parts = read_table(client, "WorldMapOverlay", 68);
    if (!parts)
        return fail(parts.error());
    auto const floors = read_floors(client);
    if (!floors)
        return fail(floors.error());
    auto const overlays = read_overlays(parts->table);

    // The maps that are painted, in the order of their numbers.
    std::map<std::uint32_t, Painted> by_id;
    for (std::uint32_t i = 0; i < areas->table.records(); ++i)
    {
        auto const& t = areas->table;
        by_id.try_emplace(t.u32(i, 0), Painted{t.u32(i, 0), t.u32(i, 1), t.u32(i, 2), std::string{t.string(i, 3)}, 0,
                                               Bounds{real(t, i, 4), real(t, i, 5), real(t, i, 6), real(t, i, 7)}, true,
                                               t.u32(i, 9) == 0xFFFFFFFF, {}});
    }
    std::vector<Painted> maps;
    std::vector<std::string> unpainted;
    for (auto const& [id, surface] : by_id)
    {
        auto const painted = [&](std::uint32_t floor) {
            auto map = surface;
            map.floor = floor;
            for (std::uint32_t i = 1; i <= tiles_wide * tiles_high; ++i)
                if (client.has(tile_of(map, i)))
                    return true;
            return false;
        };
        auto const before = maps.size();
        auto const add = [&](std::uint32_t floor) {
            auto map = surface;
            map.floor = floor;
            map.file = std::format("{:03}", id) + (maps.size() == before ? "" : std::format("_f{}", floor));
            if (floor != 0)
            {
                auto const own = floors->find({map.map, floor});
                map.shown = own != floors->end();
                if (map.shown)
                    map.bounds = own->second;
            }
            maps.push_back(std::move(map));
        };
        if (painted(0))
            add(0);
        for (std::uint32_t floor = 1; floor <= max_floors && painted(floor); ++floor)
            add(floor);
        // With floors of its own, a dungeon shows its surface only when it says so.
        for (auto i = before; i < maps.size(); ++i)
            if (maps[i].floor != 0 && maps[i].shown && maps[before].floor == 0)
                maps[before].shown = surface.terrain;
        if (maps.size() == before)
            unpainted.push_back(std::format("{} ({})", surface.name, id));
    }

    auto const dir = context.dir / "worldmap";
    std::error_code error;
    std::filesystem::create_directories(dir, error);
    if (error)
        return cm::unexpected(cm::paths::to_utf8(dir) + ": " + error.message());

    std::vector<Made> made(maps.size());
    auto const make = [&](std::size_t i) -> Done {
        auto const& map = maps[i];
        Image canvas{tiles_wide * tile, tiles_high * tile};
        bool any = false;
        auto const put = [&](std::string const& file, std::uint32_t width, std::uint32_t height, std::int64_t x, std::int64_t y) {
            auto const bytes = client.has(file) ? client.read(file) : cm::unexpected(file);
            auto const image = bytes ? read_blp(*bytes) : cm::unexpected(bytes.error());
            if (!image)
            {
                made[i].missing.push_back(bytes ? file + ": " + image.error() : image.error());
                return;
            }
            lay(canvas, *image, width, height, x, y);
            any = true;
        };
        for (std::uint32_t t = 0; t < tiles_wide * tiles_high; ++t)
            put(tile_of(map, t + 1), tile, tile, std::int64_t{t % tiles_wide} * tile, std::int64_t{t / tiles_wide} * tile);
        if (!any)
            return {};
        if (auto const own = overlays.find(map.id); map.floor == 0 && own != overlays.end())
            for (auto const& overlay : own->second)
            {
                std::uint32_t number = 0;
                for (std::uint32_t y = 0; y < overlay.height; y += tile)
                    for (std::uint32_t x = 0; x < overlay.width; x += tile)
                        put(directory_of(map.name) + overlay.name + std::format("{}.blp", ++number),
                            std::min(tile, overlay.width - x), std::min(tile, overlay.height - y), std::int64_t{overlay.x} + x,
                            std::int64_t{overlay.y} + y);
            }
        auto const out = scaled(cropped(canvas, shown_width, shown_height), options.scale);
        made[i].entry = described(map, out);
        return write_png(dir / (map.file + ".png"), out, options.colors);
    };
    if (auto done = share(context, maps.size(), make); !done)
        return cm::unexpected(std::move(done.error()));

    std::vector<std::string> files;
    std::vector<std::string> unknown;
    std::string index;
    for (std::size_t i = 0; i < made.size(); ++i)
    {
        if (context.note && !made[i].missing.empty())
            context.note(std::format("world maps: {}: {} pieces missing or damaged: {}", maps[i].file, made[i].missing.size(),
                                     some_of(made[i].missing)));
        if (made[i].entry.empty())
            continue;
        if (!maps[i].bounds.known())
            unknown.push_back(std::format("{} ({})", maps[i].name, maps[i].file));
        index += (files.empty() ? "" : ",\n") + made[i].entry;
        files.push_back("worldmap/" + maps[i].file + ".png");
    }
    if (context.note)
    {
        if (!unpainted.empty())
            context.note(std::format("world maps: {} not painted in this client: {}", unpainted.size(), some_of(unpainted)));
        if (!unknown.empty())
            context.note(std::format("world maps: {} of which the client does not say what they show: {}", unknown.size(),
                                     some_of(unknown)));
    }
    if (context.say)
        context.say(std::format("world maps: {} made", files.size()));
    std::string grids;
    for (auto const& [id, surface] : by_id)
        if (surface.area == 0)
            if (auto const grid = grid_of(client, surface); !grid.empty())
                grids += (grids.empty() ? "" : ",\n") + grid;
    if (!grids.empty())
        grids = ",\"grids\":[\n" + grids + "\n]";
    if (auto done = write_file(dir / "index.json", "{\"maps\":[\n" + index + "\n]" + grids + "}\n"); !done)
        return fail(done.error());
    files.emplace_back("worldmap/index.json");
    return files;
}

} // namespace cm::extract
