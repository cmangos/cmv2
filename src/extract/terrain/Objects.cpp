// SPDX-License-Identifier: MIT
#include "extract/terrain/Objects.h"

#include "extract/images/Making.h"
#include "extract/manifest/Manifest.h"
#include "extract/terrain/WholeModels.h"
#include "terrain/ObjectsFile.h"

#include <cm/paths/Paths.h>

#include <algorithm>
#include <format>
#include <map>
#include <set>
#include <system_error>
#include <utility>

namespace cm::extract
{

namespace
{

struct Made
{
    std::string name; // of its file
    terrain::Solid solid = terrain::Solid::passes;
    std::string error{}; // it is damaged
    terrain::Box box{};
    std::vector<std::uint8_t> bytes{}; // when it stops
    std::uint32_t number = terrain::unknown; // among those written
    std::set<std::string> gone{}; // what it is furnished with, and could not be read
};

bool stops(terrain::ModelSource const& source)
{
    return std::ranges::any_of(source.groups, [](auto const& group) { return !group.triangles.empty(); });
}

// The client furnishes it with the first of its sets: a group for each object, where it stands in the building.
cm::expected<void, std::string> furnish(PartContext const& context, WholeBuilding& building, std::set<std::string>& gone)
{
    std::map<std::string, terrain::ModelSource> furniture;
    for (auto const& object : building.objects)
    {
        if (object.set != 0 || object.model.empty())
            continue;
        auto const name = file_of(object.model);
        auto its = furniture.find(name);
        if (its == furniture.end())
        {
            auto read = read_whole_object(context.client, name);
            if (!read)
                gone.insert(name);
            its = furniture.emplace(name, read ? std::move(read->source) : terrain::ModelSource{}).first;
        }
        for (auto group : its->second.groups)
        {
            if (building.source.groups.size() >= terrain::max_groups)
                return cm::unexpected(std::string{"damaged (it is furnished with too much)"});
            std::array<double, 4> const turned{static_cast<double>(object.turned[0]), static_cast<double>(object.turned[1]), static_cast<double>(object.turned[2]),
                static_cast<double>(object.turned[3])};
            for (auto& vertex : group.vertices)
            {
                auto const at = terrain::turn(turned, terrain::Vec{static_cast<double>(vertex[0]), static_cast<double>(vertex[1]), static_cast<double>(vertex[2])} *
                    static_cast<double>(object.scale));
                vertex = {static_cast<float>(at.x + static_cast<double>(object.where[0])), static_cast<float>(at.y + static_cast<double>(object.where[1])),
                    static_cast<float>(at.z + static_cast<double>(object.where[2]))};
            }
            terrain::ModelSource alone;
            alone.groups.push_back(std::move(group));
            alone.groups.front().box = alone.box().value_or(terrain::Box{});
            building.source.groups.push_back(std::move(alone.groups.front()));
        }
    }
    return {};
}

void read_model(PartContext const& context, LiquidKinds const& kinds, Made& out)
{
    auto const damaged = [&](std::string error) {
        out.solid = terrain::Solid::damaged;
        out.error = std::move(error);
    };
    if (!context.client.has(out.name))
    {
        out.solid = terrain::Solid::lacks;
        return;
    }
    terrain::ModelSource source;
    if (out.name.ends_with(".wmo"))
    {
        auto building = read_whole_building(context.client, out.name, kinds);
        if (!building)
            return damaged(building.error());
        // The client never looks for what stops a body in such a group: a room of Stormwind that nobody enters.
        constexpr std::uint32_t unreachable = 0x80;
        for (auto& group : building->source.groups)
            if ((group.flags & unreachable) != 0)
                group.triangles.clear();
        if (auto const done = furnish(context, *building, out.gone); !done)
            return damaged(done.error());
        source = std::move(building->source);
        if (!stops(source))
            return;
        terrain::ModelSource dry; // the box of what stops, not of its water
        for (auto const& group : source.groups)
            dry.groups.push_back({.flags = 0, .box = {}, .vertices = group.vertices, .triangles = group.triangles});
        out.box = dry.box().value_or(terrain::Box{});
    }
    else
    {
        auto object = read_whole_object(context.client, out.name);
        if (!object)
            return damaged(object.error());
        source = std::move(object->source);
        if (!stops(source))
            return;
        if (!object->box)
            return damaged(object->box.error());
        out.box = *object->box;
    }
    out.solid = terrain::Solid::stops;
    out.bytes = encode(source);
}

} // namespace

PartResult make_objects(PartContext const& context)
{
    auto const& client = context.client;
    auto const version = client.expansion();
    auto const table = read_table(client, "GameObjectDisplayInfo", version == link::Expansion::classic ? 48 : version == link::Expansion::tbc ? 72 : 76);
    if (!table)
        return cm::unexpected(table.error());
    auto const kinds = liquid_kinds(client);
    if (!kinds)
        return cm::unexpected(kinds.error());

    std::map<std::uint32_t, std::string> files; // of each display
    std::vector<Made> models;
    std::map<std::string, std::size_t> by_name;
    for (std::uint32_t r = 0; r < table->table.records(); ++r)
        if (auto const number = table->table.u32(r, 0); !files.emplace(number, file_of(std::string{table->table.string(r, 1)})).second)
            return cm::unexpected(std::format("DBFilesClient\\GameObjectDisplayInfo.dbc: damaged (the display {} comes twice)", number));
    for (auto const& [number, file] : files)
        if (!file.empty() && by_name.try_emplace(file, models.size()).second)
            models.push_back({.name = file});
    if (auto done = share(context, models.size(), [&](std::size_t i) -> Done {
            read_model(context, *kinds, models[i]);
            return {};
        });
        !done)
        return cm::unexpected(done.error());

    std::vector<std::vector<std::uint8_t>> all;
    std::vector<std::string> damaged;
    std::set<std::string> lacking;
    std::set<std::string> gone;
    for (auto& model : models)
    {
        if (model.solid == terrain::Solid::stops)
        {
            model.number = static_cast<std::uint32_t>(all.size());
            all.push_back(std::move(model.bytes));
        }
        else if (model.solid == terrain::Solid::damaged)
            damaged.push_back(std::format("{} ({})", json_text(model.name), json_text(model.error)));
        else if (model.solid == terrain::Solid::lacks)
            lacking.insert(json_text(model.name));
        for (auto const& name : model.gone)
            gone.insert(json_text(name));
    }
    std::vector<terrain::Display> displays;
    std::map<terrain::Solid, std::size_t> counts;
    for (auto const& [number, file] : files)
    {
        terrain::Display one{.number = number, .solid = terrain::Solid::nameless, .model = terrain::unknown, .box = {}};
        if (!file.empty())
        {
            auto const& model = models[by_name.at(file)];
            one.solid = model.solid;
            one.model = model.number;
            one.box = model.box;
        }
        ++counts[one.solid];
        displays.push_back(one);
    }
    if (context.note)
    {
        auto const list = [](std::set<std::string> const& names) { return some_of({names.begin(), names.end()}); };
        if (!damaged.empty())
            context.note(std::format("objects: {} models could not be read, nothing is known of them: {}", damaged.size(), some_of(damaged)));
        if (!lacking.empty())
            context.note(std::format("objects: {} models are not in the client, nothing of them stops anybody: {}", lacking.size(), list(lacking)));
        if (!gone.empty())
            context.note(std::format("objects: {} models that buildings are furnished with could not be read, one passes through them: {}", gone.size(), list(gone)));
    }

    auto const folder = context.dir / std::string{parts::objects.place};
    std::error_code error;
    std::filesystem::create_directories(folder, error);
    if (error)
        return cm::unexpected(cm::paths::to_utf8(context.dir) + ": " + error.message());
    auto const count = all.size();
    auto const path = folder / std::string{terrain::objects_file};
    if (auto written = write_file(path, terrain::objects_bytes(version, std::move(all), displays)); !written)
        return cm::unexpected(written.error());
    // What the server will do with it.
    if (auto const back = terrain::Objects::open(path, version); !back)
        return cm::unexpected(back.error());
    if (context.say)
        context.say(std::format("{} displays of objects: {} stop a body, by {} models; one passes through {}; {} without their file, {} damaged, {} of no name", displays.size(),
                                counts[terrain::Solid::stops], count, counts[terrain::Solid::passes], counts[terrain::Solid::lacks], counts[terrain::Solid::damaged],
                                counts[terrain::Solid::nameless]));
    return std::vector{std::format("{}/{}", parts::objects.place, terrain::objects_file)};
}

} // namespace cm::extract
