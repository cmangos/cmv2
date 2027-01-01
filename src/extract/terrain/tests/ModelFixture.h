// SPDX-License-Identifier: MIT
// The files of a building and of an object, made by the test as the clients have them.
#pragma once

#include "extract/terrain/tests/WorldFixture.h"

namespace cm::extract::test
{

inline void put_box(bytes::Writer& w, terrain::Box const& box)
{
    for (auto const* const corner : {box.min, box.max})
        for (int i = 0; i < 3; ++i)
            w.f32(corner[i]);
}

struct FurnitureAt
{
    std::string model;
    std::array<float, 3> where{};
    std::array<float, 4> turned{0, 0, 0, 1};
    float scale = 1;
};
struct BuildingSource
{
    std::uint32_t groups = 1;
    std::uint32_t number = 0;
    std::uint16_t flags = 0;
    std::vector<std::vector<FurnitureAt>> sets = {}; // of objects
};
inline Bytes make_building(BuildingSource const& source)
{
    bytes::Writer w{1024};
    part(w, "MVER", Bytes{17, 0, 0, 0});
    bytes::Writer head{64};
    head.u32(0);
    head.u32(source.groups);
    for (int i = 0; i < 6; ++i)
        head.u32(9);
    head.u32(source.number);
    for (int i = 0; i < 6; ++i)
        head.f32(0);
    head.u16(source.flags);
    head.u16(0);
    part(w, "MOHD", std::move(head).take());
    bytes::Writer sets{64};
    bytes::Writer names{64};
    bytes::Writer objects{64};
    std::uint32_t count = 0;
    for (auto const& set : source.sets)
    {
        for (int i = 0; i < 5; ++i)
            sets.u32(0x41414141);
        sets.u32(count);
        sets.u32(static_cast<std::uint32_t>(set.size()));
        sets.u32(0);
        for (auto const& one : set)
        {
            objects.u32(static_cast<std::uint32_t>(names.size()) | 0x01000000);
            put_text(names, one.model);
            for (auto const value : one.where)
                objects.f32(value);
            for (auto const value : one.turned)
                objects.f32(value);
            objects.f32(one.scale);
            objects.u32(0);
            ++count;
        }
    }
    part(w, "MODS", std::move(sets).take());
    part(w, "MODN", std::move(names).take());
    part(w, "MODD", std::move(objects).take());
    return std::move(w).take();
}

struct GroupSource
{
    struct Triangle
    {
        std::array<std::uint16_t, 3> corners{};
        std::uint8_t flags = 0x20;
    };
    struct Pool
    {
        std::uint32_t columns = 1;
        std::uint32_t rows = 1;
        std::array<float, 3> corner{};
        std::vector<float> levels = {};
        std::vector<std::uint8_t> squares = {};
    };
    std::uint32_t flags = 0;
    terrain::Box box = {{0, 0, 0}, {10, 10, 10}};
    std::uint32_t liquid = 15;
    std::uint32_t number = 0;
    std::vector<std::array<float, 3>> vertices = {};
    std::vector<Triangle> triangles = {};
    std::vector<std::uint16_t> in_tree = {}; // none: it has no tree
    std::vector<std::uint16_t> objects = {};
    std::optional<Pool> pool = {};
};
inline Bytes make_group(GroupSource const& source)
{
    bytes::Writer body{1024};
    body.u32(1);
    body.u32(2);
    body.u32(source.flags);
    put_box(body, source.box);
    for (int i = 0; i < 4; ++i)
        body.u32(0);
    body.u32(source.liquid);
    body.u32(source.number);
    body.u32(0);
    body.u32(0);
    bytes::Writer about{64};
    bytes::Writer corners{64};
    for (auto const& one : source.triangles)
    {
        about.u8(one.flags);
        about.u8(0xFF);
        for (auto const corner : one.corners)
            corners.u16(corner);
    }
    part(body, "MOPY", std::move(about).take());
    part(body, "MOVI", std::move(corners).take());
    bytes::Writer vertices{64};
    for (auto const& one : source.vertices)
        for (auto const value : one)
            vertices.f32(value);
    part(body, "MOVT", std::move(vertices).take());
    if (!source.objects.empty())
    {
        bytes::Writer objects{64};
        for (auto const one : source.objects)
            objects.u16(one);
        part(body, "MODR", std::move(objects).take());
    }
    if (!source.in_tree.empty())
    {
        bytes::Writer tree{64};
        for (auto const one : source.in_tree)
            tree.u16(one);
        part(body, "MOBN", Bytes(16));
        part(body, "MOBR", std::move(tree).take());
    }
    if (source.pool)
    {
        bytes::Writer pool{64};
        pool.u32(source.pool->columns + 1);
        pool.u32(source.pool->rows + 1);
        pool.u32(source.pool->columns);
        pool.u32(source.pool->rows);
        for (auto const value : source.pool->corner)
            pool.f32(value);
        pool.u16(0);
        for (auto const level : source.pool->levels)
        {
            pool.u32(0x01020304);
            pool.f32(level);
        }
        pool.bytes(source.pool->squares);
        part(body, "MLIQ", std::move(pool).take());
    }
    part(body, "MOCV", Bytes(8));
    bytes::Writer w{1024};
    part(w, "MVER", Bytes{17, 0, 0, 0});
    part(w, "MOGP", std::move(body).take());
    return std::move(w).take();
}

// An object: a triangle for each three corners. `box`: that of what stops a body, as its file says it, the greatest first.
inline Bytes make_object(link::Expansion e, std::vector<std::array<float, 3>> const& vertices, std::vector<std::uint16_t> const& corners, terrain::Box const& box = {})
{
    bytes::Writer w{1024};
    w.u32(0x3032444D);
    w.u32(e == link::Expansion::wotlk ? 264 : e == link::Expansion::tbc ? 260 : 256);
    auto const head = e == link::Expansion::wotlk ? 0xD8U : 0xECU;
    while (w.size() < head - 28)
        w.u32(0x44444444);
    put_box(w, {{box.max[0], box.max[1], box.max[2]}, {box.min[0], box.min[1], box.min[2]}});
    w.f32(1);
    constexpr std::uint32_t body = 0x140;
    w.u32(static_cast<std::uint32_t>(corners.size()));
    w.u32(body);
    w.u32(static_cast<std::uint32_t>(vertices.size()));
    w.u32(body + static_cast<std::uint32_t>(corners.size()) * 2);
    while (w.size() < body)
        w.u32(0x44444444);
    for (auto const one : corners)
        w.u16(one);
    for (auto const& one : vertices)
        for (auto const value : one)
            w.f32(value);
    return std::move(w).take();
}

} // namespace cm::extract::test
