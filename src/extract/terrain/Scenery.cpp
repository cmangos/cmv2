// SPDX-License-Identifier: MIT
#include "extract/terrain/Scenery.h"

#include "extract/manifest/Manifest.h"
#include "extract/terrain/ModelFiles.h"

#include <cm/paths/Paths.h>

#include <algorithm>
#include <atomic>
#include <format>
#include <limits>
#include <set>
#include <tuple>
#include <utility>

namespace cm::extract
{

namespace
{

// What WMOAreaTable says of the rooms of the buildings: by building, by name set (that of a placement), by group. What it says of a
// building as a whole is not asked: the ground there tells better (the harbour of Stormwind).
class Rooms
{
public:
    static cm::expected<Rooms, std::string> read(ClientFiles const& client)
    {
        auto const version = client.expansion();
        auto const rooms = read_table(client, "WMOAreaTable", version == link::Expansion::classic ? 80 : 112);
        if (!rooms)
            return cm::unexpected(rooms.error());
        auto const areas = read_table(client, "AreaTable", version == link::Expansion::classic ? 100 : version == link::Expansion::tbc ? 140 : 144);
        if (!areas)
            return cm::unexpected(areas.error());
        Rooms out;
        for (std::uint32_t r = 0; r < rooms->table.records(); ++r)
            if (auto const area = rooms->table.u32(r, 10); area != 0 && area <= 0xFFFF)
                out.m_rooms.emplace(std::tuple{rooms->table.u32(r, 1), rooms->table.u32(r, 2), rooms->table.u32(r, 3)}, static_cast<std::uint16_t>(area));
        for (std::uint32_t r = 0; r < areas->table.records(); ++r)
            out.m_maps.emplace(areas->table.u32(r, 0), areas->table.u32(r, 1));
        return out;
    }
    [[nodiscard]] std::uint16_t area(std::uint32_t map, std::uint32_t building, std::uint32_t set, std::uint32_t group) const
    {
        auto const room = m_rooms.find({building, set, group});
        if (room != m_rooms.end())
            if (auto const its = m_maps.find(room->second); its != m_maps.end() && its->second == map)
                return room->second;
        return 0;
    }

private:
    std::map<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t>, std::uint16_t> m_rooms;
    std::map<std::uint32_t, std::uint32_t> m_maps; // that each area is on
};

// A model as it was read.
struct Made
{
    std::string name;
    bool building = false;
    std::string error{}; // it could not be
    std::vector<std::uint8_t> bytes{};
    std::optional<terrain::Box> box{}; // none: nothing of it stops anybody
    std::uint32_t number = terrain::unknown; // among those written
    // Of a building.
    std::uint32_t id = 0;
    std::vector<std::uint32_t> groups{}; // their numbers
    std::vector<BuildingRoot::Object> objects{};
};

// The world's files name an object as it was before the client was packed.
std::string file_of(std::string const& model)
{
    auto name = lower(model);
    if (name.ends_with(".mdx") || name.ends_with(".mdl"))
        name.replace(name.size() - 3, 3, "m2");
    return name;
}

Done read_whole_building(PartContext const& context, LiquidKinds const& kinds, Made& out)
{
    auto const root_bytes = context.client.read(out.name);
    if (!root_bytes)
        return cm::unexpected(root_bytes.error());
    auto root = read_building(*root_bytes);
    if (!root)
        return cm::unexpected(root.error());
    out.id = root->number;
    terrain::ModelSource source;
    source.building = true;
    std::vector<bool> in_a_group(root->objects.size());
    auto const stem = out.name.substr(0, out.name.rfind('.'));
    for (std::uint32_t g = 0; g < root->groups; ++g)
    {
        auto const name = std::format("{}_{:03}.wmo", stem, g);
        auto const bytes = context.client.read(name);
        if (!bytes)
            return cm::unexpected(bytes.error());
        auto group = read_building_group(*bytes, context.client.expansion(), root->liquid_types, kinds);
        if (!group)
            return cm::unexpected(name + ": " + group.error());
        for (auto const object : group->objects)
            if (object < in_a_group.size())
                in_a_group[object] = true;
        out.groups.push_back(group->number);
        source.groups.push_back(std::move(group->group));
    }
    for (std::size_t o = 0; o < root->objects.size(); ++o)
        if (in_a_group[o])
            out.objects.push_back(std::move(root->objects[o]));
    out.box = source.box();
    out.bytes = encode(source);
    return {};
}

Done read_whole_object(PartContext const& context, Made& out)
{
    auto const bytes = context.client.read(out.name);
    if (!bytes)
        return cm::unexpected(bytes.error());
    auto const source = read_object(*bytes);
    if (!source)
        return cm::unexpected(source.error());
    out.box = source->box();
    if (out.box)
        out.bytes = encode(*source);
    return {};
}

std::array<double, 4> wide(std::array<float, 4> const& turned)
{
    return {static_cast<double>(turned[0]), static_cast<double>(turned[1]), static_cast<double>(turned[2]), static_cast<double>(turned[3])};
}

} // namespace

Done make_scenery(PartContext const& context, LiquidKinds const& kinds, std::map<std::uint16_t, std::uint16_t> const& zones, std::vector<MapScenery> maps)
{
    auto const rooms = Rooms::read(context.client);
    if (!rooms)
        return cm::unexpected(rooms.error());
    std::vector<Made> models;
    std::map<std::string, std::size_t> by_name;
    auto const wanted = [&](std::string const& name, bool building) {
        auto file = building ? lower(name) : file_of(name);
        if (by_name.try_emplace(file, models.size()).second)
            models.push_back({.name = std::move(file), .building = building});
    };
    auto const read = [&](std::size_t from) {
        return share(context, models.size() - from, [&](std::size_t i) -> Done {
            auto& one = models[from + i];
            if (auto done = one.building ? read_whole_building(context, kinds, one) : read_whole_object(context, one); !done)
                one.error = done.error();
            return {};
        });
    };
    // The buildings first: they name objects of their own.
    std::set<std::string> objects;
    for (auto const& map : maps)
        for (auto const& one : map.placed)
        {
            if (one.building)
                wanted(one.model, true);
            else
                objects.insert(one.model);
        }
    if (auto done = read(0); !done)
        return done;
    std::map<std::size_t, std::set<std::uint32_t>> sets; // of each building, those that are asked for
    for (auto const& map : maps)
        for (auto const& one : map.placed)
            if (one.building)
                sets[by_name.at(lower(one.model))].insert(one.set);
    for (auto const& [building, asked] : sets)
        for (auto const& object : models[building].objects)
            if (object.set == 0 || asked.contains(object.set))
                objects.insert(object.model);
    auto const buildings = models.size();
    for (auto const& object : objects)
        if (!object.empty())
            wanted(object, false);
    if (auto done = read(buildings); !done)
        return done;

    std::vector<std::vector<std::uint8_t>> all;
    std::vector<std::string> bad_buildings;
    std::vector<std::string> bad_objects;
    for (auto& model : models)
    {
        if (!model.error.empty())
            (model.building ? bad_buildings : bad_objects).push_back(std::format("{} ({})", file_name(model.name).empty() ? "?" : json_text(model.name), json_text(model.error)));
        if (!model.box)
            continue;
        model.number = static_cast<std::uint32_t>(all.size());
        all.push_back(std::move(model.bytes));
    }
    if (context.note)
    {
        if (!bad_buildings.empty())
            context.note(std::format("terrain: {} buildings could not be read, where they stand nothing is known: {}", bad_buildings.size(), some_of(bad_buildings)));
        if (!bad_objects.empty())
            context.note(std::format("terrain: {} objects could not be read, one passes through them: {}", bad_objects.size(), some_of(bad_objects)));
    }
    auto const folder = context.dir / std::string{parts::terrain.place};
    auto const version = context.client.expansion();
    auto const count = all.size();
    auto const models_path = folder / std::string{terrain::models_file};
    std::uint32_t print = 0;
    {
        auto const bytes = terrain::models_bytes(version, std::move(all));
        print = terrain::print_of(bytes);
        if (auto written = write_file(models_path, bytes); !written)
            return written;
    }
    // What the server will do with it.
    auto back = terrain::Models::open(models_path, version);
    if (!back)
        return cm::unexpected(back.error());
    auto const shared = std::make_shared<terrain::Models const>(std::move(*back));

    std::atomic<std::size_t> placements{0};
    if (auto done = share(context, maps.size(), [&](std::size_t m) -> Done {
            auto const& map = maps[m];
            std::vector<terrain::Placement> out;
            std::vector<terrain::RoomArea> areas;
            std::map<std::pair<std::size_t, std::uint32_t>, std::uint32_t> areas_of; // of a building under a name set
            for (auto const& one : map.placed)
            {
                auto const which = by_name.at(one.building ? lower(one.model) : file_of(one.model));
                auto const& model = models[which];
                terrain::Placement placement{.where = one.where, .turned = turned_by(one.degrees), .scale = one.scale, .box = one.box, .model = model.number};
                if (model.building && !model.error.empty())
                {
                    out.push_back(placement);
                    continue;
                }
                if (model.building)
                {
                    auto const [its, is_new] = areas_of.try_emplace({which, one.name_set}, static_cast<std::uint32_t>(areas.size()));
                    if (is_new)
                    {
                        bool any = false;
                        for (auto const group : model.groups)
                        {
                            auto const area = rooms->area(map.map, model.id, one.name_set, group);
                            auto const zone = zones.find(area);
                            areas.push_back({area, zone != zones.end() ? zone->second : area});
                            any = any || area != 0;
                        }
                        if (!any)
                        {
                            areas.resize(its->second);
                            its->second = terrain::unknown;
                        }
                    }
                    placement.areas = its->second;
                    for (auto const& object : model.objects)
                    {
                        if ((object.set != 0 && object.set != one.set) || object.model.empty())
                            continue;
                        auto const& furniture = models[by_name.at(file_of(object.model))];
                        if (furniture.number == terrain::unknown)
                            continue;
                        auto const by = wide(placement.turned);
                        auto const at = placement.origin() + terrain::turn(by, {static_cast<double>(object.where[0]), static_cast<double>(object.where[1]), static_cast<double>(object.where[2])});
                        auto const turned = terrain::turn_then(by, wide(object.turned));
                        terrain::Placement its_place{.where = {static_cast<float>(at.x), static_cast<float>(at.y), static_cast<float>(at.z)},
                            .turned = {static_cast<float>(turned[0]), static_cast<float>(turned[1]), static_cast<float>(turned[2]), static_cast<float>(turned[3])},
                            .scale = object.scale,
                            .box = {},
                            .model = furniture.number};
                        its_place.box = box_of(its_place, *furniture.box);
                        out.push_back(its_place);
                    }
                }
                if (model.number == terrain::unknown)
                    continue;
                placement.box = box_of(placement, *model.box);
                out.push_back(placement);
            }
            placements += out.size();
            auto const path = folder / terrain::scenery_name(map.map);
            if (auto written = write_file(path, terrain::scenery_bytes(version, map.map, print, out, areas)); !written)
                return written;
            if (auto const good = terrain::Scenery::open(path, version, map.map, shared); !good)
                return cm::unexpected(good.error());
            return {};
        });
        !done)
        return done;
    if (context.done)
    {
        for (auto const& map : maps)
            context.done(std::format("{}/{}", parts::terrain.place, terrain::scenery_name(map.map)));
        context.done(std::format("{}/{}", parts::terrain.place, terrain::models_file));
    }
    if (context.say)
        context.say(std::format("{} buildings and objects, that stand in {} places", count, placements.load()));
    return {};
}

} // namespace cm::extract
