// SPDX-License-Identifier: MIT
#include "extract/images/Blp.h"
#include "extract/images/Png.h"

#include <cm/bytes/Writer.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>

namespace
{

void read(std::span<const std::uint8_t> bytes)
{
    using namespace cm::extract;
    auto const image = read_blp(bytes);
    if (!image)
        return;
    // Never larger in memory than eight times what is in the file (DXT1: half a byte for a pixel of four).
    if (image->pixels.size() != std::size_t{image->width} * image->height * 4 || image->pixels.size() / 8 > bytes.size())
        std::abort();
    if (image->pixels.size() <= 65536 && !to_png(scaled(*image, 0.5), 16))
        std::abort();
}

} // namespace

// Any bytes; and a header that is right, whose fields and data are the input's, so that the pictures are reached.
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    std::span<const std::uint8_t> const any{data, size};
    read(any);
    if (size < 5)
        return 0;
    constexpr std::uint8_t depths[] = {0, 1, 4, 8, 3};
    constexpr std::uint8_t kinds[] = {0, 1, 7, 8};
    cm::bytes::Writer w{1172 + size};
    w.u32(0x32504C42);
    w.u32(1);
    w.u8(static_cast<std::uint8_t>(data[0] % 5));
    w.u8(depths[data[1] % 5]);
    w.u8(kinds[data[2] % 4]);
    w.u8(0);
    w.u32(data[3]);
    w.u32(data[4]);
    w.u32(1172);
    for (int i = 0; i < 15; ++i)
        w.u32(0);
    w.u32(static_cast<std::uint32_t>(size - 5));
    for (int i = 0; i < 15; ++i)
        w.u32(0);
    for (std::uint32_t i = 0; i < 256; ++i)
        w.u32(i * 0x01030507);
    w.bytes(any.subspan(5));
    read(w.view());
    return 0;
}
