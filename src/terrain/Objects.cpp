// SPDX-License-Identifier: MIT
#include "terrain/Objects.h"

#include "extract/manifest/Manifest.h"
#include "terrain/ObjectsFile.h"

#include <cm/paths/Paths.h>

#include <zlib.h>

#include <cmath>
#include <format>
#include <utility>

namespace cm::terrain
{

bool Display::flat_at(Placement const& there) const noexcept
{
    auto const its = box_of(there, box);
    for (int i = 0; i < 3; ++i)
        if (!(its.max[i] > its.min[i]))
            return true;
    return false;
}

Display Objects::display_at(std::uint32_t which) const noexcept
{
    auto const* const at = displays_at() + std::size_t{which} * display_size;
    Display out{.number = load<std::uint32_t>(at), .solid = static_cast<Solid>(load<std::uint32_t>(at + 4)), .model = load<std::uint32_t>(at + 8), .box = {}};
    for (std::size_t i = 0; i < 3; ++i)
    {
        out.box.min[i] = load<float>(at + 12 + i * 4);
        out.box.max[i] = load<float>(at + 24 + i * 4);
    }
    return out;
}

std::optional<Display> Objects::display(std::uint32_t number) const noexcept
{
    std::uint32_t first = 0;
    std::uint32_t last = displays();
    while (first < last)
    {
        auto const middle = first + (last - first) / 2;
        auto const its = load<std::uint32_t>(displays_at() + std::size_t{middle} * display_size);
        if (its == number)
            return display_at(middle);
        if (its < number)
            first = middle + 1;
        else
            last = middle;
    }
    return std::nullopt;
}

std::optional<Model> Objects::model_of(std::uint32_t number) const noexcept
{
    auto const its = display(number);
    return its && its->model != unknown ? std::optional{model(its->model)} : std::nullopt;
}

bool Objects::hides(Display const& what, Placement const& there, Vec const& from, Vec const& to) const noexcept
{
    if (what.model == unknown)
        return false;
    auto const its = model(what.model);
    if (!its.building() && what.flat_at(there))
        return false; // nobody is stopped by it either
    auto const way = as_the_model_has_it(there, from, to - from);
    return its.meets(way.from, way.along, 1, its.building() ? Model::What::walls : Model::What::all, true).has_value();
}

cm::expected<Objects, std::string> Objects::of(std::filesystem::path const& root, link::Expansion expansion)
{
    constexpr auto part = extract::parts::objects;
    if (auto const manifest = extract::find_part(root, expansion, part); !manifest)
        return cm::unexpected(manifest.error());
    auto out = open(root / std::string{link::to_string(expansion)} / std::string{part.place} / std::string{objects_file}, expansion);
    if (!out)
        return cm::unexpected(std::format("{}. To make it again: {}", out.error(), extract::command_for(root, expansion, part)));
    return out;
}

cm::expected<Objects, std::string> Objects::open(std::filesystem::path const& path, link::Expansion expansion)
{
    auto const fail = [&](std::string const& what) { return cm::unexpected(cm::paths::to_utf8(path) + ": " + what); };
    auto file = Mapping::open(path);
    if (!file)
        return fail(file.error());
    Objects out;
    out.m_file = std::move(*file);
    out.m_bytes = out.m_file.bytes();
    if (auto const good = out.check(expansion); !good)
        return fail(good.error());
    return out;
}

cm::expected<Objects, std::string> Objects::parse(std::vector<std::uint8_t> bytes, link::Expansion expansion)
{
    Objects out;
    out.m_memory = std::move(bytes);
    out.m_bytes = out.m_memory;
    if (auto const good = out.check(expansion); !good)
        return cm::unexpected(good.error());
    return out;
}

cm::expected<void, std::string> Objects::check(link::Expansion expansion) const
{
    auto const fail = [](std::string what) { return cm::unexpected(std::move(what)); };
    auto const word = [&](std::size_t at) { return load<std::uint32_t>(m_bytes.data() + at); };
    if (m_bytes.size() < models_header)
        return fail(std::format("truncated ({} bytes)", m_bytes.size()));
    if (word(0) != objects_magic)
        return fail("not a file of the models of the game's objects");
    if (word(4) != objects_format)
        return fail(std::format("format {}, this program reads {}: extract the client's data again (cm_extract --only objects)", word(4), objects_format));
    if (word(8) != static_cast<std::uint32_t>(expansion))
        return fail("of another version");
    if (auto const size = load<std::uint64_t>(m_bytes.data() + 16); size != m_bytes.size())
        return fail(std::format("{} bytes, its header says {}", m_bytes.size(), size));
    auto const rest = m_bytes.subspan(models_header);
    if (crc32_z(0, rest.data(), rest.size()) != word(12))
        return fail("damaged (its checksum is wrong)");
    auto const displays_from = models_header + std::uint64_t{models()} * 16;
    auto const displays_end = displays_from + std::uint64_t{displays()} * display_size;
    if (displays_end > m_bytes.size())
        return fail("damaged (its index)");
    if (auto const bad = first_bad_model(m_bytes, models_header, models(), displays_end); bad != models())
        return fail(std::format("damaged (its model {})", bad));
    for (std::uint32_t d = 0; d < displays(); ++d)
    {
        auto const one = display_at(d);
        bool good = d == 0 || display_at(d - 1).number < one.number;
        good = good && one.solid >= Solid::stops && one.solid <= Solid::nameless && (one.solid == Solid::stops ? one.model < models() : one.model == unknown);
        for (std::size_t i = 0; i < 3; ++i)
            good = good && std::isfinite(one.box.min[i]) && std::isfinite(one.box.max[i]);
        if (!good)
            return fail(std::format("damaged (its display {})", one.number));
    }
    return {};
}

} // namespace cm::terrain
