// SPDX-License-Identifier: MIT
#include "extract/terrain/ModelFiles.h"

#include "extract/terrain/Parts.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <numbers>
#include <utility>

namespace cm::extract
{

namespace
{

using View = std::span<const std::uint8_t>;

bool good_turn(std::array<float, 4>& turned) noexcept // made of length 1
{
    double length = 0;
    for (auto const part : turned)
        length += static_cast<double>(part) * static_cast<double>(part);
    length = std::sqrt(length);
    if (!(length > 1e-3 && length < 1e3))
        return false;
    for (auto& part : turned)
        part = static_cast<float>(static_cast<double>(part) / length);
    return true;
}

// The least and the greatest of a box of the client.
terrain::Box read_box(bytes::Reader& r)
{
    terrain::Box out;
    for (auto& value : out.min)
        value = r.f32();
    for (auto& value : out.max)
        value = r.f32();
    return out;
}
bool good_box(terrain::Box const& box) noexcept
{
    return std::ranges::all_of(box.min, good_level) && std::ranges::all_of(box.max, good_level);
}

// What the client's flags of a triangle say.
constexpr std::uint8_t detail = 0x04;       // to be seen only: a body goes through it, another triangle may stop it there
constexpr std::uint8_t drawn = 0x20;
constexpr std::uint8_t wall = 0x40; // of those never drawn: what keeps a body out, not a floor (0x08 alone: the walk of a rampart)
constexpr std::uint8_t lets_sight_by = 0x02; // the player's own view goes through it, and so do the spells

// The number LiquidType gives to the water of a group; 0: it has none. `mine`: what the group says; `square`: the first of its squares that
// has any, 15: none has.
std::uint16_t water_type(std::uint32_t mine, unsigned square, std::uint32_t flags, bool liquid_types, link::Expansion version)
{
    constexpr std::uint32_t not_said = 15;
    if (mine == not_said)
        mine = 0;
    else if (!liquid_types)
        ++mine;
    if (mine == 0 && square != 15)
        mine = square + 1;
    if (mine == 0 || mine > 0xFFFF)
        return 0;
    constexpr std::uint32_t first_of_a_place = 21; // of one dungeon, one zone: as it is
    if (mine >= first_of_a_place)
        return static_cast<std::uint16_t>(mine);
    auto const kind = (mine - 1) & 3;
    if (version != link::Expansion::wotlk)
        return static_cast<std::uint16_t>(kind + 1);
    constexpr std::uint32_t is_ocean = 0x80000;
    constexpr std::array<std::uint16_t, 4> in_buildings{13, 14, 19, 20};
    return kind == 0 && (flags & is_ocean) != 0 ? in_buildings[1] : in_buildings.at(kind);
}

// Of a finite angle in degrees. Not std::sin nor std::cos: their last bits are those of each system's library, and the files must be the
// same whatever system made them. Sums and products alone are the same everywhere (and never two in one: CMakeLists.txt of src/terrain).
std::pair<double, double> sine_and_cosine(double degrees) noexcept
{
    auto const within = std::fmod(degrees, 360.0); // exact
    auto const quarters = std::floor(within / 90 + 0.5);
    auto const x = (within - quarters * 90) * std::numbers::pi / 180; // an eighth of a turn at most
    auto const square = x * x;
    double sine = 1;
    double cosine = 1;
    for (int n = 18; n > 0; n -= 2) // their series, from the least term
    {
        sine = 1 - sine * square / (n * (n + 1));
        cosine = 1 - cosine * square / (n * (n - 1));
    }
    sine *= x;
    switch (static_cast<int>(quarters) & 3)
    {
        case 0: return {sine, cosine};
        case 1: return {cosine, -sine};
        case 2: return {-sine, -cosine};
        default: return {-cosine, sine};
    }
}

// Where the head of an object tells what stops a body in it: a box, a radius, then its triangles and their corners.
cm::expected<std::size_t, std::string> solid_part(View bytes)
{
    bytes::Reader r{bytes};
    constexpr std::uint32_t magic = 0x3032444D; // "MD20"
    auto const is_one = r.u32() == magic;
    auto const version = r.u32();
    if (!r.ok() || !is_one)
        return cm::unexpected(std::string{"damaged (not a model)"});
    constexpr std::uint32_t of_wotlk = 264;
    return std::size_t{version >= of_wotlk ? 0xBCU : 0xD0U};
}

} // namespace

std::array<float, 4> turned_by(std::array<float, 3> const& degrees)
{
    auto const about = [](float by, double more, std::size_t axis) {
        auto const [sine, cosine] = sine_and_cosine((static_cast<double>(by) + more) / 2);
        std::array<double, 4> out{0, 0, 0, cosine};
        out.at(axis) = sine;
        return out;
    };
    // Their axes and ours: y is up there, and they look the other way.
    auto const whole = terrain::turn_then(about(degrees[1], 180, 2), terrain::turn_then(about(degrees[0], 0, 1), about(degrees[2], 0, 0)));
    std::array<float, 4> out{};
    std::ranges::transform(whole, out.begin(), [](double value) { return static_cast<float>(value); });
    return out;
}

cm::expected<BuildingRoot, std::string> read_building(View bytes)
{
    auto const fail = [](char const* what) { return cm::unexpected(std::format("damaged ({})", what)); };
    BuildingRoot out;
    bool head = false;
    View sets;
    View names;
    View objects;
    bool const whole = each_part(bytes, [&](std::uint32_t name, View body) {
        if (name == part("MOHD"))
        {
            bytes::Reader r{body};
            r.skip(4);
            out.groups = r.u32();
            r.skip(0x20 - 8);
            out.number = r.u32();
            r.skip(24);
            out.liquid_types = (r.u16() & 4) != 0;
            head = r.ok();
        }
        else if (name == part("MODS"))
            sets = body;
        else if (name == part("MODN"))
            names = body;
        else if (name == part("MODD"))
            objects = body;
        return true;
    });
    if (!whole || !head)
        return fail("not a whole building");
    if (out.groups > terrain::max_groups)
        return fail("its groups");
    for (bytes::Reader r{objects}; r.remaining() >= 40;)
    {
        BuildingRoot::Object one;
        one.model = text_at(names, r.u32() & 0xFFFFFF);
        for (auto& value : one.where)
            value = r.f32();
        for (auto& value : one.turned)
            value = r.f32();
        one.scale = r.f32();
        r.skip(4);
        // One of a cave of 3.3.5a is of no size at all: not there, but it has its number.
        if (!std::ranges::all_of(one.where, good_level) || !good_turn(one.turned) || !(one.scale > 0 && one.scale < 1000))
            one.model.clear();
        one.set = 0xFFFFFFFF; // of none: never there
        out.objects.push_back(std::move(one));
    }
    bytes::Reader r{sets};
    for (std::uint32_t set = 0; r.remaining() >= 32; ++set)
    {
        r.skip(20);
        std::size_t const from = r.u32();
        std::size_t const count = r.u32();
        r.skip(4);
        for (auto o = from; o < out.objects.size() && o - from < count; ++o)
            if (out.objects[o].set == 0xFFFFFFFF)
                out.objects[o].set = set;
    }
    return out;
}

cm::expected<BuildingGroup, std::string> read_building_group(View bytes, link::Expansion version, bool liquid_types, LiquidKinds const& kinds)
{
    auto const fail = [](char const* what) { return cm::unexpected(std::format("damaged ({})", what)); };
    // One of the Undercity of 1.12.1 lacks its last byte, of the colours: what is not read here may be cut.
    bytes::Reader file{bytes};
    while (file.remaining() >= 8 && file.u32() != part("MOGP"))
        file.skip(file.u32());
    std::size_t const its_size = file.u32();
    auto const group = file.bytes(std::min(its_size, file.remaining()));
    if (!file.ok() || group.size() < 0x44)
        return fail("not a whole group");
    BuildingGroup out;
    bytes::Reader head{group.first(0x44)};
    head.skip(8);
    out.group.flags = head.u32();
    out.group.box = read_box(head);
    head.skip(16);
    auto const liquid = head.u32();
    out.number = head.u32();
    if (!good_box(out.group.box))
        return fail("the box of a group");

    View about;
    View corners;
    View vertices;
    View solid;
    View water;
    View objects;
    std::array const wanted{std::pair{part("MOPY"), &about}, std::pair{part("MOVI"), &corners}, std::pair{part("MOVT"), &vertices}, std::pair{part("MOBR"), &solid},
        std::pair{part("MLIQ"), &water}, std::pair{part("MODR"), &objects}};
    std::size_t found = 0;
    for (bytes::Reader r{group.subspan(0x44)}; r.remaining() >= 8;)
    {
        auto const name = r.u32();
        std::size_t const size = r.u32();
        auto const its = std::ranges::find(wanted, name, [](auto const& one) { return one.first; });
        if (its != wanted.end() && size > r.remaining())
            return fail("a group is cut");
        auto const body = r.bytes(std::min(size, r.remaining()));
        if (its == wanted.end())
            continue;
        if (its->second->empty())
            *its->second = body;
        found += its < wanted.begin() + 3 ? 1 : 0;
    }
    if (found < 3)
        return fail("a group is cut");
    for (bytes::Reader r{objects}; r.remaining() >= 2;)
        out.objects.push_back(r.u16());

    for (bytes::Reader r{vertices}; r.remaining() >= vertices.size() % 12 + 12;)
    {
        auto& one = out.group.vertices.emplace_back();
        for (auto& value : one)
            value = r.f32();
        if (!std::ranges::all_of(one, good_level))
            return fail("the vertices of a group");
    }
    // The client looks for what stops a body among those its tree has.
    std::vector<bool> in_tree(about.size() / 2, solid.empty());
    for (bytes::Reader r{solid}; r.remaining() >= 2;)
        if (std::size_t const one = r.u16(); one < in_tree.size())
            in_tree[one] = true;
    bytes::Reader flags{about};
    bytes::Reader r{corners};
    for (std::size_t t = 0; t < in_tree.size(); ++t)
    {
        auto const flag = flags.u8();
        flags.skip(1);
        terrain::ModelSource::Triangle one;
        for (auto& corner : one.corners)
            corner = r.u16();
        one.see_through = (flag & lets_sight_by) != 0;
        one.never_drawn = (flag & (drawn | wall)) == wall;
        if (!r.ok() || std::ranges::any_of(one.corners, [&](auto corner) { return corner >= out.group.vertices.size(); }))
            return fail("the triangles of a group");
        if ((flag & detail) == 0 && in_tree[t])
            out.group.triangles.push_back(one);
    }

    if (!water.empty())
    {
        bytes::Reader w{water};
        auto const across = w.u32();
        auto const along = w.u32();
        auto const columns = w.u32();
        auto const rows = w.u32();
        terrain::ModelSource::Water its;
        its.x = w.f32();
        its.y = w.f32();
        w.skip(4 + 2);
        constexpr std::uint32_t most = 0x1000;
        if (!w.ok() || columns == 0 || rows == 0 || columns > most || rows > most || across != columns + 1 || along != rows + 1 || !good_level(its.x) || !good_level(its.y))
            return fail("the water of a group");
        if (w.remaining() < std::size_t{across} * along * 8 + std::size_t{columns} * rows)
            return fail("the water of a group");
        its.columns = static_cast<std::uint16_t>(columns);
        its.rows = static_cast<std::uint16_t>(rows);
        for (std::size_t i = 0; i < std::size_t{across} * along; ++i)
        {
            w.skip(4);
            auto const level = w.f32();
            its.levels.push_back(good_level(level) ? level : 0); // a corner of no square may have any
        }
        unsigned square = 15;
        for (std::size_t i = 0; i < std::size_t{columns} * rows; ++i)
        {
            auto const one = w.u8() & 0xFU;
            its.squares.push_back(one != 15);
            if (square == 15)
                square = one;
        }
        its.type = water_type(liquid, square, out.group.flags, liquid_types, version);
        if (its.type != 0 && square != 15)
            out.group.water = std::move(its);
    }
    else if (auto const type = water_type(liquid, 15, out.group.flags, liquid_types, version); type != 0)
        out.group.water = terrain::ModelSource::Water{.type = type, .everywhere = true, .level = out.group.box.max[2]};
    if (auto& its = out.group.water)
    {
        if (version != link::Expansion::wotlk)
            its->kind = static_cast<terrain::Liquid>((its->type - 1) & 3);
        else if (auto const kind = kinds.find(its->type); kind != kinds.end())
            its->kind = kind->second;
        else
            its.reset(); // the client would not know it either
    }
    return out;
}

cm::expected<terrain::Box, std::string> read_object_box(View bytes)
{
    auto const from = solid_part(bytes);
    if (!from)
        return cm::unexpected(from.error());
    bytes::Reader r{bytes};
    r.skip(*from);
    auto box = read_box(r);
    if (!r.ok() || !good_box(box))
        return cm::unexpected(std::string{"damaged (the box of what stops a body in it)"});
    for (int i = 0; i < 3; ++i) // most files have the greatest first: the client takes them in either order
        if (box.max[i] < box.min[i])
            std::swap(box.min[i], box.max[i]);
    return box;
}

cm::expected<terrain::ModelSource, std::string> read_object(View bytes)
{
    auto const fail = [](char const* what) { return cm::unexpected(std::format("damaged ({})", what)); };
    auto const from = solid_part(bytes);
    if (!from)
        return cm::unexpected(from.error());
    bytes::Reader head{bytes};
    head.skip(*from + 24 + 4); // its box, its radius
    std::size_t const corners = head.u32();
    std::size_t const corners_at = head.u32();
    std::size_t const vertices = head.u32();
    std::size_t const vertices_at = head.u32();
    if (!head.ok())
        return fail("not a whole model");
    auto const there = [&](std::size_t at, std::size_t count, std::size_t size) { return at <= bytes.size() && count <= (bytes.size() - at) / size; };
    if (!there(corners_at, corners, 2) || !there(vertices_at, vertices, 12) || corners % 3 != 0 || vertices > 0x10000)
        return fail("what stops a body in it");
    terrain::ModelSource out;
    if (corners == 0)
        return out;
    auto& group = out.groups.emplace_back();
    bytes::Reader points{bytes.subspan(vertices_at, vertices * 12)};
    for (std::size_t v = 0; v < vertices; ++v)
    {
        auto& one = group.vertices.emplace_back();
        for (auto& value : one)
            value = points.f32();
        if (!std::ranges::all_of(one, good_level))
            return fail("what stops a body in it");
    }
    bytes::Reader its{bytes.subspan(corners_at, corners * 2)};
    for (std::size_t t = 0; t < corners / 3; ++t)
    {
        auto& one = group.triangles.emplace_back();
        one.see_through = true;
        for (auto& corner : one.corners)
        {
            corner = its.u16();
            if (corner >= vertices)
                return fail("what stops a body in it");
        }
    }
    return out;
}

} // namespace cm::extract
