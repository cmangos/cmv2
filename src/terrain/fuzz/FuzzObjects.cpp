// SPDX-License-Identifier: MIT
#include "terrain/Objects.h"

#include <zlib.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

// The input: a file of the game's objects; its head is put right.
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    using namespace cm::terrain;
    std::vector<std::uint8_t> file{data, data + size};
    file.resize(std::max(size, models_header));
    auto const put = [&](std::size_t at, std::uint64_t value, std::size_t bytes = 4) {
        for (std::size_t b = 0; b < bytes; ++b)
            file[at + b] = static_cast<std::uint8_t>(value >> (8 * b));
    };
    put(0, objects_magic);
    put(4, objects_format);
    put(8, 1);
    put(16, file.size(), 8);
    put(12, crc32_z(0, file.data() + models_header, file.size() - models_header));
    auto const all = Objects::parse(std::move(file), cm::link::Expansion::tbc);
    if (!all)
        return 0;
    for (std::uint32_t d = 0; d < std::min(all->displays(), 8U); ++d)
    {
        auto const one = all->display(all->display_at(d).number);
        if (!one)
            __builtin_trap();
        static_cast<void>(one->flat_at({.turned = {0, 0, 0.6F, 0.8F}, .box = {}}));
        if (auto const model = all->model_of(one->number))
            for (int i = 0; i < 16; ++i)
                static_cast<void>(model->meets({i % 4 * 3.0 - 5, i / 4 * 3.0 - 5, 9}, {0.5, 0.5, -20}, 1, Model::What::floors, false));
    }
    return 0;
}
