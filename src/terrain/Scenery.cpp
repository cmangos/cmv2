// SPDX-License-Identifier: MIT
#include "terrain/Scenery.h"

#include <cm/paths/Paths.h>

#include <zlib.h>

#include <cmath>
#include <format>

namespace cm::terrain
{

namespace
{

std::array<double, 4> back(Placement const& placement) noexcept
{
    auto const& by = placement.turned;
    return {-static_cast<double>(by[0]), -static_cast<double>(by[1]), -static_cast<double>(by[2]), static_cast<double>(by[3])};
}
// As the model has it.
Vec into(Placement const& placement, std::array<double, 4> const& back, Vec const& point) noexcept
{
    return turn(back, point - placement.origin()) * (1 / static_cast<double>(placement.scale));
}

} // namespace

Segment as_the_model_has_it(Placement const& placement, Vec const& from, Vec const& along) noexcept
{
    auto const turned = back(placement);
    return {into(placement, turned, from), turn(turned, along) * (1 / static_cast<double>(placement.scale))};
}

Placement Scenery::placement(std::uint32_t which) const noexcept
{
    auto const* const at = placements_at() + std::size_t{which} * placement_size;
    Placement out;
    for (std::size_t i = 0; i < 3; ++i)
        out.where[i] = load<float>(at + i * 4);
    for (std::size_t i = 0; i < 4; ++i)
        out.turned[i] = load<float>(at + 12 + i * 4);
    out.scale = load<float>(at + 28);
    for (std::size_t i = 0; i < 3; ++i)
    {
        out.box.min[i] = load<float>(at + 32 + i * 4);
        out.box.max[i] = load<float>(at + 44 + i * 4);
    }
    out.model = load<std::uint32_t>(at + 56);
    out.areas = load<std::uint32_t>(at + 60);
    return out;
}

std::uint8_t const* Scenery::placements_at() const noexcept
{
    return m_bytes.data() + scenery_header + std::size_t{load<std::uint32_t>(m_bytes.data() + 32)} * node_size;
}

// look(placement), nearly the nearest first, of those whose box the segment touches before `until`; true: enough.
template <class Look>
void Scenery::each(Vec const& from, Vec const& along, double const& until, Look&& look) const
{
    if (placements() == 0)
        return;
    std::array const start{from.x, from.y, from.z};
    std::array const way{along.x, along.y, along.z};
    walk(m_bytes.data() + scenery_header, frame_at(m_bytes.data() + 48), from, along, until, [&](std::uint32_t first, std::uint32_t count) {
        for (std::uint32_t p = first; p < first + count; ++p)
        {
            auto const* const box = placements_at() + std::size_t{p} * placement_size + 32;
            double enters = 0;
            double leaves = until;
            for (std::size_t i = 0; i < 3 && enters <= leaves; ++i)
            {
                constexpr double skin = 0.01; // the box is in the floats of the world
                auto const least = static_cast<double>(load<float>(box + i * 4)) - skin - start[i];
                auto const most = static_cast<double>(load<float>(box + 12 + i * 4)) + skin - start[i];
                if (way[i] == 0)
                {
                    if (least > 0 || most < 0)
                        leaves = -1;
                    continue;
                }
                auto const a = least / way[i];
                auto const b = most / way[i];
                enters = std::max(enters, std::min(a, b));
                leaves = std::min(leaves, std::max(a, b));
            }
            if (enters <= leaves && look(placement(p)))
                return true;
        }
        return false;
    });
}

Scenery::Below Scenery::below(Vec const& point) const noexcept
{
    Below out;
    auto const deepest = static_cast<double>(frame_at(m_bytes.data() + 48).least[2]) - 1;
    Vec const down{0, 0, deepest - point.z};
    if (!(down.z < 0))
        return out;
    double until = 1; // the first floor of a building: what is under it is not asked for
    double nearest = 1;
    double unsure = 2;
    each(point, down, until, [&](Placement const& placement) {
        if (placement.model == unknown)
        {
            unsure = std::min(unsure, (static_cast<double>(placement.box.max[2]) - point.z) / down.z);
            return false;
        }
        auto const model = m_models->model(placement.model);
        auto const way = as_the_model_has_it(placement, point, down);
        auto const touch = model.meets(way.from, way.along, model.building() ? until : std::min(until, nearest), Model::What::floors, false);
        if (!touch)
            return false;
        auto const height = point.z + down.z * touch->at;
        if (touch->at <= nearest)
        {
            nearest = touch->at;
            out.height = height;
        }
        if (model.building())
        {
            until = touch->at;
            out.room = Room{.height = height, .flags = load<std::uint32_t>(model.group_at(touch->group) + 4)};
            if (placement.areas != unknown)
            {
                auto const* const its = placements_at() + std::size_t{placements()} * placement_size + (std::size_t{placement.areas} + touch->group) * area_size;
                out.room->area = load<std::uint16_t>(its);
                out.room->zone = load<std::uint16_t>(its + 2);
            }
        }
        return false;
    });
    out.unsure = unsure <= nearest;
    return out;
}

bool Scenery::hides(Vec const& from, Vec const& to) const noexcept
{
    bool out = false;
    auto const along = to - from;
    double const until = 1;
    each(from, along, until, [&](Placement const& placement) {
        if (placement.model == unknown)
            return false; // not known: seen
        auto const model = m_models->model(placement.model);
        if (!model.building())
            return false;
        auto const way = as_the_model_has_it(placement, from, along);
        out = model.meets(way.from, way.along, until, Model::What::walls, true).has_value();
        return out;
    });
    return out;
}

std::optional<Model::Pool> Scenery::pool(Vec const& point) const noexcept
{
    std::optional<Model::Pool> out;
    double const until = 1;
    each(point, Vec{}, until, [&](Placement const& placement) {
        if (placement.model == unknown)
            return false;
        auto const model = m_models->model(placement.model);
        if (!model.building())
            return false;
        auto const its = model.pool(into(placement, back(placement), point));
        if (!its)
            return false;
        // A building stands straight, or leans too little for its water to.
        auto const level = placement.origin().z + its->level * static_cast<double>(placement.scale);
        bool const in_it = point.z <= level;
        bool const in_one = out && point.z <= out->level;
        if (!out || (in_it != in_one ? in_it : in_it ? level < out->level : level > out->level))
            out = Model::Pool{its->kind, its->type, level};
        return false;
    });
    return out;
}

cm::expected<Scenery, std::string> Scenery::open(std::filesystem::path const& path, link::Expansion expansion, std::uint32_t map,
    std::shared_ptr<Models const> models)
{
    auto const fail = [&](std::string const& what) { return cm::unexpected(cm::paths::to_utf8(path) + ": " + what); };
    auto file = Mapping::open(path);
    if (!file)
        return fail(file.error());
    Scenery out;
    out.m_models = std::move(models);
    out.m_file = std::move(*file);
    out.m_bytes = out.m_file.bytes();
    if (auto const good = out.check(expansion, map); !good)
        return fail(good.error());
    return out;
}

cm::expected<Scenery, std::string> Scenery::parse(std::vector<std::uint8_t> bytes, link::Expansion expansion, std::uint32_t map,
    std::shared_ptr<Models const> models)
{
    Scenery out;
    out.m_models = std::move(models);
    out.m_memory = std::move(bytes);
    out.m_bytes = out.m_memory;
    if (auto const good = out.check(expansion, map); !good)
        return cm::unexpected(good.error());
    return out;
}

cm::expected<void, std::string> Scenery::check(link::Expansion expansion, std::uint32_t map) const
{
    auto const fail = [](std::string what) { return cm::unexpected(std::move(what)); };
    auto const word = [&](std::size_t at) { return load<std::uint32_t>(m_bytes.data() + at); };
    if (m_bytes.size() < scenery_header)
        return fail(std::format("truncated ({} bytes)", m_bytes.size()));
    if (word(0) != scenery_magic)
        return fail("not a file of scenery");
    if (word(4) != scenery_format)
        return fail(std::format("format {}, this program reads {}: extract the client's data again (cm_extract --only terrain)", word(4), scenery_format));
    if (word(8) != static_cast<std::uint32_t>(expansion))
        return fail("of another version");
    if (word(12) != map)
        return fail(std::format("of the map {}, not {}", word(12), map));
    if (auto const size = load<std::uint64_t>(m_bytes.data() + 16); size != m_bytes.size())
        return fail(std::format("{} bytes, its header says {}", m_bytes.size(), size));
    auto const rest = m_bytes.subspan(scenery_header);
    if (crc32_z(0, rest.data(), rest.size()) != word(24))
        return fail("damaged (its checksum is wrong)");
    if (word(28) != m_models->print())
        return fail("made with other models: extract the client's data again (cm_extract --only terrain)");
    std::uint64_t const nodes = word(32);
    std::uint64_t const count = word(36);
    std::uint64_t const areas = word(40);
    if (scenery_header + nodes * node_size + count * placement_size + areas * area_size > m_bytes.size() ||
        !good_tree(m_bytes.subspan(scenery_header, nodes * node_size), frame_at(m_bytes.data() + 48), count))
        return fail("damaged (its tree)");
    for (std::uint32_t p = 0; p < count; ++p)
    {
        auto const one = placement(p);
        constexpr double the_end = 1e6;
        double turned = 0;
        for (auto const part : one.turned)
            turned += static_cast<double>(part) * static_cast<double>(part);
        bool good = std::abs(turned - 1) < 1e-3 && one.scale > 0 && std::isfinite(one.scale); // a NaN fails
        for (std::size_t i = 0; i < 3; ++i)
            good = good && std::abs(static_cast<double>(one.where[i])) < the_end && std::abs(static_cast<double>(one.box.min[i])) < the_end && std::abs(static_cast<double>(one.box.max[i])) < the_end;
        if (good && one.model != unknown)
            good = one.model < m_models->count() && (one.areas == unknown || one.areas + std::uint64_t{m_models->model(one.model).groups()} <= areas);
        if (!good)
            return fail(std::format("damaged (its placement {})", p));
    }
    return {};
}

} // namespace cm::terrain
