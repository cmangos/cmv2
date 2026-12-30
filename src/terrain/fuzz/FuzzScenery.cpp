// SPDX-License-Identifier: MIT
#include "terrain/Scenery.h"

#include <zlib.h>

#include <cstddef>
#include <cstdint>
#include <vector>

// The input: one byte that says how it is cut in two, a file of models then the scenery of a map; their heads are put right.
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    using namespace cm::terrain;
    if (size < 2)
        return 0;
    std::span<const std::uint8_t> const rest{data + 1, size - 1};
    auto const cut = rest.size() * data[0] / 255;
    auto const file = [](std::span<const std::uint8_t> bytes, std::size_t head) {
        std::vector<std::uint8_t> out{bytes.begin(), bytes.end()};
        out.resize(std::max(out.size(), head));
        return out;
    };
    auto const put = [](std::vector<std::uint8_t>& to, std::size_t at, std::uint64_t value, std::size_t bytes = 4) {
        for (std::size_t b = 0; b < bytes; ++b)
            to[at + b] = static_cast<std::uint8_t>(value >> (8 * b));
    };
    constexpr auto version = cm::link::Expansion::tbc;
    auto models = file(rest.first(cut), models_header);
    put(models, 0, models_magic);
    put(models, 4, models_format);
    put(models, 8, 1);
    put(models, 16, models.size(), 8);
    auto const print = crc32_z(0, models.data() + models_header, models.size() - models_header);
    put(models, 12, print);
    auto map = file(rest.subspan(cut), scenery_header);
    put(map, 0, scenery_magic);
    put(map, 4, scenery_format);
    put(map, 8, 1);
    put(map, 12, 0);
    put(map, 16, map.size(), 8);
    put(map, 24, crc32_z(0, map.data() + scenery_header, map.size() - scenery_header));
    put(map, 28, print);
    auto read = Models::parse(std::move(models), version);
    if (!read)
        return 0;
    auto const scenery = Scenery::parse(std::move(map), version, 0, std::make_shared<Models const>(std::move(*read)));
    if (!scenery)
        return 0;
    for (std::uint32_t p = 0; p < std::min(scenery->placements(), 4U); ++p)
    {
        auto const at = scenery->placement(p).origin();
        for (int i = 0; i < 16; ++i)
        {
            Vec const from = at + Vec{i % 4 * 3.0 - 5, i / 4 * 3.0 - 5, 3};
            static_cast<void>(scenery->below(from));
            static_cast<void>(scenery->hides(from, at));
            static_cast<void>(scenery->pool(from));
        }
    }
    return 0;
}
