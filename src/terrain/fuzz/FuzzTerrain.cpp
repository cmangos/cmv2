// SPDX-License-Identifier: MIT
#include "terrain/Terrain.h"

#include <zlib.h>

#include <cstddef>
#include <cstdint>
#include <vector>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    using namespace cm::terrain;
    // The input: what follows the index, after a header that is right and an index drawn from the input's first bytes.
    std::vector<std::uint8_t> file(header_size + index_size);
    auto const put = [&](std::size_t at, std::uint64_t value, std::size_t bytes = 4) {
        for (std::size_t b = 0; b < bytes; ++b)
            file[at + b] = static_cast<std::uint8_t>(value >> (8 * b));
    };
    for (std::size_t i = 0; i < size && i < 64; ++i)
        file[header_size + i] = data[i];
    if (size > 64)
    {
        put(36, data[0] % 4U);
        file.insert(file.end(), data + 64, data + size);
    }
    put(0, file_magic);
    put(4, file_format);
    put(8, 1);
    put(16, file.size(), 8);
    put(24, crc32_z(0, file.data() + header_size, file.size() - header_size));
    if (auto const terrain = Terrain::parse(std::move(file), cm::link::Expansion::tbc, 0))
        for (int i = 0; i < 1024; ++i) // the first tiles, a point in each half of a chunk
            static_cast<void>(terrain->at(17066.0F - static_cast<float>(i / 32) * 16.7F, 17066.0F - static_cast<float>(i % 32) * 16.7F, 10));
    return 0;
}
