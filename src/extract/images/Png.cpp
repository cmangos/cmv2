// SPDX-License-Identifier: MIT
#include "extract/images/Png.h"

#include <cm/bytes/Writer.h>

#include <zlib.h>

#include <algorithm>
#include <cstddef>
#include <span>
#include <string_view>
#include <utility>

namespace cm::extract
{

namespace
{

// The kinds of pixels of a PNG, all of 8 bits.
constexpr std::uint8_t rgb = 2;
constexpr std::uint8_t of_palette = 3;
constexpr std::uint8_t rgba = 6;

void chunk(bytes::Writer& out, std::string_view name, std::span<const std::uint8_t> body)
{
    std::vector<std::uint8_t> named{name.begin(), name.end()};
    named.insert(named.end(), body.begin(), body.end());
    out.be(static_cast<std::uint32_t>(body.size()));
    out.bytes(named);
    out.be(static_cast<std::uint32_t>(crc32(0, named.data(), static_cast<uInt>(named.size()))));
}

cm::expected<std::vector<std::uint8_t>, std::string> written(Image const& image, std::uint8_t kind,
                                                            std::span<const std::uint8_t> pixels,
                                                            std::span<const std::uint8_t> palette)
{
    auto const row = pixels.size() / image.height;
    std::vector<std::uint8_t> plain;
    plain.reserve(pixels.size() + image.height);
    for (std::size_t y = 0; y < image.height; ++y)
    {
        plain.push_back(0); // the row as it is, not its difference with another
        auto const from = pixels.subspan(y * row, row);
        plain.insert(plain.end(), from.begin(), from.end());
    }
    auto size = compressBound(static_cast<uLong>(plain.size()));
    std::vector<std::uint8_t> packed(size);
    if (compress2(packed.data(), &size, plain.data(), static_cast<uLong>(plain.size()), Z_BEST_COMPRESSION) != Z_OK)
        return cm::unexpected(std::string{"zlib does not compress it"});
    packed.resize(size);

    bytes::Writer out{packed.size() + palette.size() + 100};
    out.bytes(std::to_array<std::uint8_t>({0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'}));
    bytes::Writer head{13};
    head.be(image.width);
    head.be(image.height);
    head.bytes(std::to_array<std::uint8_t>({8, kind, 0, 0, 0}));
    chunk(out, "IHDR", head.view());
    if (!palette.empty())
        chunk(out, "PLTE", palette);
    chunk(out, "IDAT", packed);
    chunk(out, "IEND", {});
    return std::move(out).take();
}

} // namespace

cm::expected<std::vector<std::uint8_t>, std::string> to_png(Image const& image, std::uint32_t colors)
{
    if (image.width == 0 || image.height == 0)
        return cm::unexpected(std::string{"an empty picture"});
    if (!opaque(image))
        return written(image, rgba, image.pixels, {});
    if (colors != 0)
    {
        auto const few = indexed(image, colors);
        return written(image, of_palette, few.pixels, few.palette);
    }
    std::vector<std::uint8_t> all;
    all.reserve(image.pixels.size() / 4 * 3);
    for (std::size_t at = 0; at < image.pixels.size(); at += 4)
        all.insert(all.end(), {image.pixels[at], image.pixels[at + 1], image.pixels[at + 2]});
    return written(image, rgb, all, {});
}

} // namespace cm::extract
