// SPDX-License-Identifier: MIT
#include "terrain/SceneryFile.h"

#include "terrain/ObjectsFile.h"

#include <zlib.h>

#include <cmath>
#include <utility>

namespace cm::terrain
{

namespace
{

using Bytes = std::vector<std::uint8_t>;

void put(Bytes& out, std::uint64_t value, std::size_t size)
{
    for (std::size_t b = 0; b < size; ++b)
        out.push_back(static_cast<std::uint8_t>(value >> (8 * b)));
}
void put(Bytes& out, float value) { put(out, std::bit_cast<std::uint32_t>(value), 4); }
void set(Bytes& out, std::size_t at, std::uint64_t value, std::size_t size = 4)
{
    for (std::size_t b = 0; b < size; ++b)
        out[at + b] = static_cast<std::uint8_t>(value >> (8 * b));
}
void put(Bytes& out, Frame const& frame)
{
    for (auto const& part : {frame.least, frame.step})
        for (auto const value : part)
            put(out, value);
}
void put(Bytes& out, Box const& box)
{
    for (auto const* const corner : {box.min, box.max})
        for (int i = 0; i < 3; ++i)
            put(out, corner[i]);
}
void align(Bytes& out, std::size_t to) { out.resize((out.size() + to - 1) / to * to); }

struct Around
{
    Box box;
    bool any = false;
    void add(std::array<float, 3> const& point)
    {
        for (std::size_t i = 0; i < 3; ++i)
        {
            box.min[i] = any ? std::min(box.min[i], point[i]) : point[i];
            box.max[i] = any ? std::max(box.max[i], point[i]) : point[i];
        }
        any = true;
    }
    void add(Box const& other)
    {
        add(std::array{other.min[0], other.min[1], other.min[2]});
        add(std::array{other.max[0], other.max[1], other.max[2]});
    }
};

Bytes water_bytes(ModelSource::Water const& water)
{
    Bytes out{std::to_underlying(water.kind), static_cast<std::uint8_t>(water.everywhere ? 1 : 0)};
    put(out, water.type, 2);
    put(out, water.columns, 2);
    put(out, water.rows, 2);
    put(out, water.x);
    put(out, water.y);
    put(out, water.level);
    if (water.everywhere)
        return out;
    for (auto const level : water.levels)
        put(out, level);
    auto const squares = out.size();
    out.resize(squares + (water.squares.size() + 7) / 8);
    for (std::size_t s = 0; s < water.squares.size(); ++s)
        if (water.squares[s])
            out[squares + s / 8] |= static_cast<std::uint8_t>(1U << (s % 8));
    return out;
}

} // namespace

std::optional<Box> ModelSource::box() const
{
    Around out;
    for (auto const& group : groups)
    {
        for (auto const& triangle : group.triangles)
            for (auto const corner : triangle.corners)
                out.add(group.vertices[corner]);
        if (group.water)
            out.add(group.box);
    }
    return out.any ? std::optional{out.box} : std::nullopt;
}

std::vector<std::uint8_t> encode(ModelSource const& model)
{
    struct One
    {
        std::array<std::uint16_t, 3> corners;
        std::uint16_t group;
    };
    std::vector<One> triangles;
    std::vector<Box> boxes;
    std::vector<std::uint32_t> firsts;
    Bytes vertices;
    for (std::size_t g = 0; g < model.groups.size(); ++g)
    {
        auto const& group = model.groups[g];
        firsts.push_back(static_cast<std::uint32_t>(vertices.size() / vertex_size));
        constexpr std::uint32_t unused = 0xFFFFFFFF;
        std::vector<std::uint32_t> number(group.vertices.size(), unused);
        std::uint32_t used = 0;
        for (auto const& triangle : group.triangles)
        {
            One one{{}, static_cast<std::uint16_t>(g | (triangle.see_through ? unsigned{see_through} : 0U) | (triangle.never_drawn ? unsigned{never_drawn} : 0U))};
            Around box;
            for (std::size_t i = 0; i < 3; ++i)
            {
                auto const corner = triangle.corners[i];
                box.add(group.vertices[corner]);
                if (number[corner] == unused)
                {
                    number[corner] = used++;
                    for (auto const value : group.vertices[corner])
                        put(vertices, value);
                }
                one.corners[i] = static_cast<std::uint16_t>(number[corner]);
            }
            triangles.push_back(one);
            boxes.push_back(box.box);
        }
    }
    constexpr std::uint32_t in_a_leaf = 4;
    auto const tree = make_tree(boxes, in_a_leaf);

    Bytes out;
    put(out, model.building ? 1 : 0, 4);
    put(out, model.groups.size(), 4);
    put(out, tree.nodes.size() / node_size, 4);
    put(out, triangles.size(), 4);
    put(out, vertices.size() / vertex_size, 4);
    put(out, 0, 4);
    put(out, triangles.empty() ? Frame{{0, 0, 0}, {1, 1, 1}} : tree.frame);
    out.insert(out.end(), tree.nodes.begin(), tree.nodes.end());
    out.insert(out.end(), vertices.begin(), vertices.end());
    for (auto const t : tree.order)
    {
        for (auto const corner : triangles[t].corners)
            put(out, corner, 2);
        put(out, triangles[t].group, 2);
    }
    auto const groups = out.size();
    for (std::size_t g = 0; g < model.groups.size(); ++g)
    {
        put(out, firsts[g], 4);
        put(out, model.groups[g].flags, 4);
        put(out, model.groups[g].box);
        put(out, 0, 4);
    }
    for (std::size_t g = 0; g < model.groups.size(); ++g)
        if (auto const& water = model.groups[g].water)
        {
            set(out, groups + g * group_size + 32, out.size());
            auto const bytes = water_bytes(*water);
            out.insert(out.end(), bytes.begin(), bytes.end());
            align(out, 4);
        }
    align(out, 8);
    return out;
}

namespace
{

// A header, where each model is, `table`, the models.
Bytes file_of_models(std::uint32_t magic, std::uint32_t format, link::Expansion expansion, std::vector<Bytes> models, std::size_t count, Bytes const& table)
{
    Bytes out(models_header);
    auto start = models_header + models.size() * 16 + table.size();
    auto size = start;
    for (auto const& model : models)
        size += model.size();
    out.reserve(size);
    for (auto const& model : models)
    {
        put(out, start, 8);
        put(out, model.size(), 8);
        start += model.size();
    }
    out.insert(out.end(), table.begin(), table.end());
    for (auto& model : models)
    {
        out.insert(out.end(), model.begin(), model.end());
        Bytes{}.swap(model);
    }
    set(out, 0, magic);
    set(out, 4, format);
    set(out, 8, static_cast<std::uint32_t>(expansion));
    set(out, 16, out.size(), 8);
    set(out, 24, models.size());
    set(out, 28, count);
    set(out, 12, crc32_z(0, out.data() + models_header, out.size() - models_header));
    return out;
}

} // namespace

std::vector<std::uint8_t> models_bytes(link::Expansion expansion, std::vector<std::vector<std::uint8_t>> models)
{
    return file_of_models(models_magic, models_format, expansion, std::move(models), 0, {});
}

std::vector<std::uint8_t> objects_bytes(link::Expansion expansion, std::vector<std::vector<std::uint8_t>> models, std::span<const Display> displays)
{
    Bytes table;
    for (auto const& one : displays)
    {
        put(table, one.number, 4);
        put(table, std::to_underlying(one.solid), 4);
        put(table, one.model, 4);
        put(table, one.box);
    }
    align(table, 8); // the models begin there
    return file_of_models(objects_magic, objects_format, expansion, std::move(models), displays.size(), table);
}

std::uint32_t print_of(std::span<const std::uint8_t> models) noexcept
{
    return load<std::uint32_t>(models.data() + 12);
}

Box box_of(Placement const& placement, Box const& of)
{
    std::array const by{static_cast<double>(placement.turned[0]), static_cast<double>(placement.turned[1]), static_cast<double>(placement.turned[2]),
        static_cast<double>(placement.turned[3])};
    Around out;
    for (unsigned corner = 0; corner < 8; ++corner)
    {
        auto const side = [&](unsigned i) { return static_cast<double>((corner >> i & 1) != 0 ? of.max[i] : of.min[i]); };
        auto const at = placement.origin() + turn(by, Vec{side(0), side(1), side(2)} * static_cast<double>(placement.scale));
        out.add(std::array{static_cast<float>(at.x), static_cast<float>(at.y), static_cast<float>(at.z)});
    }
    return out.box;
}

std::vector<std::uint8_t> scenery_bytes(link::Expansion expansion, std::uint32_t map, std::uint32_t models_print, std::span<const Placement> placements,
    std::span<const RoomArea> areas)
{
    std::vector<Box> boxes;
    boxes.reserve(placements.size());
    for (auto const& placement : placements)
        boxes.push_back(placement.box);
    auto const tree = make_tree(boxes, 2);
    Bytes out;
    put(out, scenery_magic, 4);
    put(out, scenery_format, 4);
    put(out, static_cast<std::uint32_t>(expansion), 4);
    put(out, map, 4);
    put(out, 0, 8);
    put(out, 0, 4);
    put(out, models_print, 4);
    put(out, tree.nodes.size() / node_size, 4);
    put(out, placements.size(), 4);
    put(out, areas.size(), 4);
    put(out, 0, 4);
    put(out, placements.empty() ? Frame{{0, 0, 0}, {1, 1, 1}} : tree.frame);
    put(out, 0, 8);
    out.insert(out.end(), tree.nodes.begin(), tree.nodes.end());
    for (auto const p : tree.order)
    {
        auto const& one = placements[p];
        for (auto const value : one.where)
            put(out, value);
        for (auto const value : one.turned)
            put(out, value);
        put(out, one.scale);
        put(out, one.box);
        put(out, one.model, 4);
        put(out, one.areas, 4);
    }
    for (auto const& one : areas)
    {
        put(out, one.area, 2);
        put(out, one.zone, 2);
    }
    align(out, 8);
    set(out, 16, out.size(), 8);
    set(out, 24, crc32_z(0, out.data() + scenery_header, out.size() - scenery_header));
    return out;
}

} // namespace cm::terrain
