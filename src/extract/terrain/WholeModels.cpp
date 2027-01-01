// SPDX-License-Identifier: MIT
#include "extract/terrain/WholeModels.h"

#include "extract/images/Making.h"

#include <format>
#include <utility>

namespace cm::extract
{

std::string file_of(std::string const& model)
{
    auto name = lower(model);
    if (name.ends_with(".mdx") || name.ends_with(".mdl"))
        name.replace(name.size() - 3, 3, "m2");
    return name;
}

cm::expected<WholeBuilding, std::string> read_whole_building(ClientFiles const& client, std::string const& name, LiquidKinds const& kinds)
{
    auto const root_bytes = client.read(name);
    if (!root_bytes)
        return cm::unexpected(root_bytes.error());
    auto root = read_building(*root_bytes);
    if (!root)
        return cm::unexpected(root.error());
    WholeBuilding out;
    out.number = root->number;
    out.source.building = true;
    std::vector<bool> in_a_group(root->objects.size());
    auto const stem = name.substr(0, name.rfind('.'));
    for (std::uint32_t g = 0; g < root->groups; ++g)
    {
        auto const file = std::format("{}_{:03}.wmo", stem, g);
        auto const bytes = client.read(file);
        if (!bytes)
            return cm::unexpected(bytes.error());
        auto group = read_building_group(*bytes, client.expansion(), root->liquid_types, kinds);
        if (!group)
            return cm::unexpected(file + ": " + group.error());
        for (auto const object : group->objects)
            if (object < in_a_group.size())
                in_a_group[object] = true;
        // The client never looks for what stops a body in such a group, nor for who stands in it: a room of Stormwind that nobody enters. Its
        // water, it does.
        constexpr std::uint32_t unreachable = 0x80;
        if ((group->group.flags & unreachable) != 0)
            group->group.triangles.clear();
        out.groups.push_back(group->number);
        out.source.groups.push_back(std::move(group->group));
    }
    for (std::size_t o = 0; o < root->objects.size(); ++o)
        if (in_a_group[o])
            out.objects.push_back(std::move(root->objects[o]));
    return out;
}

cm::expected<WholeObject, std::string> read_whole_object(ClientFiles const& client, std::string const& name)
{
    auto const bytes = client.read(name);
    if (!bytes)
        return cm::unexpected(bytes.error());
    auto source = read_object(*bytes);
    if (!source)
        return cm::unexpected(source.error());
    return WholeObject{std::move(*source), read_object_box(*bytes)};
}

cm::expected<LiquidKinds, std::string> liquid_kinds(ClientFiles const& client)
{
    LiquidKinds out;
    if (client.expansion() != link::Expansion::wotlk)
        return out;
    auto const liquids = read_table(client, "LiquidType", 180);
    if (!liquids)
        return cm::unexpected(liquids.error());
    for (std::uint32_t r = 0; r < liquids->table.records(); ++r)
        if (auto const kind = liquids->table.u32(r, 3); kind <= std::to_underlying(terrain::Liquid::slime))
            out.emplace(liquids->table.u32(r, 0), static_cast<terrain::Liquid>(kind));
    return out;
}

} // namespace cm::extract
