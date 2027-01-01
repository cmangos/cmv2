// SPDX-License-Identifier: MIT
#include "terrain/Models.h"

#include <cm/paths/Paths.h>

#include <zlib.h>

#include <cmath>
#include <format>

namespace cm::terrain
{

namespace
{

using View = std::span<const std::uint8_t>;

Vec vertex_at(std::uint8_t const* at) noexcept
{
    return {static_cast<double>(load<float>(at)), static_cast<double>(load<float>(at + 4)), static_cast<double>(load<float>(at + 8))};
}

bool all_finite(std::uint8_t const* at, std::size_t count) noexcept
{
    for (std::size_t i = 0; i < count; ++i)
        if (!std::isfinite(load<float>(at + i * 4)))
            return false;
    return true;
}

bool good_pool(View model, std::size_t at) noexcept
{
    if (at % 4 != 0 || at > model.size() || model.size() - at < pool_size)
        return false;
    auto const* const pool = model.data() + at;
    if (pool[0] > std::to_underlying(Liquid::slime) || pool[1] > 1 || !all_finite(pool + 8, 3))
        return false;
    if (pool[1] == 1)
        return true;
    std::size_t const columns = load<std::uint16_t>(pool + 4);
    std::size_t const rows = load<std::uint16_t>(pool + 6);
    auto const corners = (columns + 1) * (rows + 1);
    return columns != 0 && rows != 0 && model.size() - at - pool_size >= corners * 4 + (columns * rows + 7) / 8 && all_finite(pool + pool_size, corners);
}

bool good_model(View model) noexcept
{
    if (model.size() < model_header)
        return false;
    auto const word = [&](std::size_t i) { return std::uint64_t{load<std::uint32_t>(model.data() + i * 4)}; };
    auto const groups = word(1);
    auto const nodes = word(2);
    auto const triangles = word(3);
    auto const vertices = word(4);
    auto const nodes_end = model_header + nodes * node_size;
    auto const vertices_end = nodes_end + vertices * vertex_size;
    auto const triangles_end = vertices_end + triangles * triangle_size;
    if (word(0) > 1 || groups > max_groups || triangles_end + groups * group_size > model.size())
        return false;
    if (!good_tree(model.subspan(model_header, nodes * node_size), frame_at(model.data() + 24), triangles) ||
        !all_finite(model.data() + nodes_end, vertices * 3))
        return false;
    auto const* const group = model.data() + triangles_end;
    for (std::size_t g = 0; g < groups; ++g)
    {
        auto const* const at = group + g * group_size;
        auto const pool = load<std::uint32_t>(at + 32);
        if (!all_finite(at + 8, 6) || (pool != 0 && !good_pool(model, pool)))
            return false;
    }
    for (std::size_t t = 0; t < triangles; ++t)
    {
        auto const* const at = model.data() + vertices_end + t * triangle_size;
        auto const its = load<std::uint16_t>(at + 6) & unsigned{group_bits};
        if (its >= groups)
            return false;
        std::uint64_t const first = load<std::uint32_t>(group + its * group_size);
        for (std::size_t i = 0; i < 3; ++i)
            if (first + load<std::uint16_t>(at + i * 2) >= vertices)
                return false;
    }
    return true;
}

} // namespace

std::optional<Touch> Model::meets(Vec const& from, Vec const& along, double until, What what, bool any) const noexcept
{
    std::optional<Touch> out;
    if (word(2) == 0)
        return out;
    auto const* const triangles = triangles_at();
    auto const* const vertices = vertices_at();
    walk(nodes_at(), frame_at(m_at + 24), from, along, until, [&](std::uint32_t first, std::uint32_t count) {
        for (std::uint32_t t = first; t < first + count; ++t)
        {
            auto const* const triangle = triangles + std::size_t{t} * triangle_size;
            auto const group = load<std::uint16_t>(triangle + 6);
            if (what == What::walls && (group & see_through) != 0)
                continue;
            auto const* const its = vertices + std::size_t{load<std::uint32_t>(group_at(group & unsigned{group_bits}))} * vertex_size;
            auto const corner = [&](std::size_t i) { return vertex_at(its + std::size_t{load<std::uint16_t>(triangle + i * 2)} * vertex_size); };
            auto const a = corner(0);
            auto const one = corner(1) - a;
            auto const two = corner(2) - a;
            auto const p = cross(along, two);
            auto const facing = dot(one, p); // more than 0: it faces where the segment comes from
            if (what == What::floors ? !(facing > 0) : facing == 0)
                continue;
            // What passes on the very line between two triangles touches both.
            constexpr double edge = 1e-6;
            auto const s = from - a;
            auto const u = dot(s, p) / facing;
            if (!(u >= -edge && u <= 1 + edge))
                continue;
            auto const q = cross(s, one);
            auto const v = dot(along, q) / facing;
            if (!(v >= -edge && u + v <= 1 + edge))
                continue;
            auto const at = dot(two, q) / facing;
            if (!(at >= 0 && at <= until))
                continue;
            until = at;
            out = Touch{at, group & unsigned{group_bits}};
            if (any)
                return true;
        }
        return false;
    });
    return out;
}

std::optional<Model::Pool> Model::pool(Vec const& point) const noexcept
{
    std::optional<Pool> out;
    std::array const at{point.x, point.y, point.z};
    bool in_one = false;
    for (std::uint32_t g = 0; g < groups(); ++g)
    {
        auto const* const group = group_at(g);
        auto const where = load<std::uint32_t>(group + 32);
        if (where == 0)
            continue;
        bool inside = true;
        for (std::size_t i = 0; i < 3 && inside; ++i)
        {
            constexpr double near_enough = 0.1;
            inside = at[i] >= static_cast<double>(load<float>(group + 8 + i * 4)) - near_enough && at[i] <= static_cast<double>(load<float>(group + 20 + i * 4)) + near_enough;
        }
        if (!inside)
            continue;
        auto const* const pool = m_at + where;
        auto level = static_cast<double>(load<float>(pool + 16));
        if (pool[1] == 0)
        {
            std::size_t const columns = load<std::uint16_t>(pool + 4);
            std::size_t const rows = load<std::uint16_t>(pool + 6);
            auto const right = (point.x - static_cast<double>(load<float>(pool + 8))) / pool_square;
            auto const down = (point.y - static_cast<double>(load<float>(pool + 12))) / pool_square;
            if (!(right >= 0 && right < static_cast<double>(columns) && down >= 0 && down < static_cast<double>(rows)))
                continue;
            auto const column = static_cast<std::size_t>(right);
            auto const row = static_cast<std::size_t>(down);
            auto const* const levels = pool + pool_size;
            auto const square = row * columns + column;
            if ((levels[(columns + 1) * (rows + 1) * 4 + square / 8] >> (square % 8) & 1) == 0)
                continue;
            auto const corner = [&](std::size_t r, std::size_t c) { return static_cast<double>(load<float>(levels + (r * (columns + 1) + c) * 4)); };
            auto const x = right - static_cast<double>(column);
            auto const y = down - static_cast<double>(row);
            auto const above = corner(row, column) + (corner(row, column + 1) - corner(row, column)) * x;
            auto const below = corner(row + 1, column) + (corner(row + 1, column + 1) - corner(row + 1, column)) * x;
            level = above + (below - above) * y;
        }
        bool const in_it = point.z <= level;
        // In two of them: the one whose surface is the nearest.
        if (out && (in_it != in_one ? in_one : in_it ? out->level <= level : out->level >= level))
            continue;
        in_one = in_it;
        out = Pool{static_cast<Liquid>(pool[0]), load<std::uint16_t>(pool + 2), level};
    }
    return out;
}

std::uint32_t first_bad_model(View file, std::size_t index, std::uint32_t count, std::uint64_t first) noexcept
{
    for (std::uint32_t i = 0; i < count; ++i)
    {
        auto const at = load<std::uint64_t>(file.data() + index + std::size_t{i} * 16);
        auto const size = load<std::uint64_t>(file.data() + index + std::size_t{i} * 16 + 8);
        if (at < first || at % 8 != 0 || at > file.size() || size > file.size() - at || !good_model(file.subspan(at, size)))
            return i;
    }
    return count;
}

cm::expected<Models, std::string> Models::open(std::filesystem::path const& path, link::Expansion expansion)
{
    auto const fail = [&](std::string const& what) { return cm::unexpected(cm::paths::to_utf8(path) + ": " + what); };
    auto file = Mapping::open(path);
    if (!file)
        return fail(file.error());
    Models out;
    out.m_file = std::move(*file);
    out.m_bytes = out.m_file.bytes();
    if (auto const good = out.check(expansion); !good)
        return fail(good.error());
    return out;
}

cm::expected<Models, std::string> Models::parse(std::vector<std::uint8_t> bytes, link::Expansion expansion)
{
    Models out;
    out.m_memory = std::move(bytes);
    out.m_bytes = out.m_memory;
    if (auto const good = out.check(expansion); !good)
        return cm::unexpected(good.error());
    return out;
}

cm::expected<void, std::string> Models::check(link::Expansion expansion) const
{
    auto const fail = [](std::string what) { return cm::unexpected(std::move(what)); };
    auto const word = [&](std::size_t at) { return load<std::uint32_t>(m_bytes.data() + at); };
    if (m_bytes.size() < models_header)
        return fail(std::format("truncated ({} bytes)", m_bytes.size()));
    if (word(0) != models_magic)
        return fail("not a file of models");
    if (word(4) != models_format)
        return fail(std::format("format {}, this program reads {}: extract the client's data again (cm_extract --only terrain)", word(4), models_format));
    if (word(8) != static_cast<std::uint32_t>(expansion))
        return fail("of another version");
    if (auto const size = load<std::uint64_t>(m_bytes.data() + 16); size != m_bytes.size())
        return fail(std::format("{} bytes, its header says {}", m_bytes.size(), size));
    auto const rest = m_bytes.subspan(models_header);
    if (crc32_z(0, rest.data(), rest.size()) != word(12))
        return fail("damaged (its checksum is wrong)");
    auto const index_end = models_header + std::uint64_t{word(24)} * 16;
    if (index_end > m_bytes.size())
        return fail("damaged (its index)");
    if (auto const bad = first_bad_model(m_bytes, models_header, word(24), index_end); bad != word(24))
        return fail(std::format("damaged (its model {})", bad));
    return {};
}

} // namespace cm::terrain
