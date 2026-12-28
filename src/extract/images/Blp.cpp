// SPDX-License-Identifier: MIT
#include "extract/images/Blp.h"

#include <cm/bytes/Reader.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <format>

namespace cm::extract
{

namespace
{

constexpr std::uint32_t magic = 0x32504C42; // "BLP2"
constexpr std::size_t header_size = 148;
constexpr std::size_t palette_size = 1024; // 256 colours, of 4 bytes

constexpr std::uint8_t with_palette = 1;
constexpr std::uint8_t dxt = 2;
constexpr std::uint8_t raw = 3;

using Pixel = std::array<std::uint8_t, 4>;       // red, green, blue, alpha
using Alphas = std::array<std::uint8_t, 16>;     // of a block of 4 × 4 pixels
using Colors = std::array<Pixel, 4>;

Pixel from_565(std::uint16_t color) noexcept
{
    auto const r = (color >> 11) & 0x1F;
    auto const g = (color >> 5) & 0x3F;
    auto const b = color & 0x1F;
    return {static_cast<std::uint8_t>((r << 3) | (r >> 2)), static_cast<std::uint8_t>((g << 2) | (g >> 4)),
            static_cast<std::uint8_t>((b << 3) | (b >> 2)), 255};
}

// The four colours of a block: two given, two between them. In DXT1, when the first is not above the second, one between
// them and black, which is transparent in a picture that has an alpha.
Colors colors_of(std::uint16_t a, std::uint16_t b, bool dxt1, bool alpha) noexcept
{
    Colors out{from_565(a), from_565(b), Pixel{0, 0, 0, 255}, Pixel{0, 0, 0, 255}};
    bool const three = dxt1 && a <= b;
    for (std::size_t c = 0; c < 3; ++c)
    {
        int const x = out[0][c];
        int const y = out[1][c];
        out[2][c] = static_cast<std::uint8_t>(three ? (x + y) / 2 : (2 * x + y) / 3);
        if (!three)
            out[3][c] = static_cast<std::uint8_t>((x + 2 * y) / 3);
    }
    if (three && alpha)
        out[3][3] = 0;
    return out;
}

// Four bits for each pixel.
Alphas alphas_dxt3(std::uint64_t bits) noexcept
{
    Alphas out{};
    for (std::size_t i = 0; i < out.size(); ++i)
        out[i] = static_cast<std::uint8_t>(((bits >> (4 * i)) & 0xF) * 17);
    return out;
}

// Two alphas, and three bits for each pixel: one of them, or of those between them.
Alphas alphas_dxt5(std::uint64_t bits) noexcept
{
    auto const a = static_cast<unsigned>(bits & 0xFF);
    auto const b = static_cast<unsigned>((bits >> 8) & 0xFF);
    std::array<std::uint8_t, 8> values{static_cast<std::uint8_t>(a), static_cast<std::uint8_t>(b), 0, 0, 0, 0, 0, 255};
    unsigned const parts = a > b ? 7 : 5;
    for (unsigned i = 1; i < parts; ++i)
        values[i + 1] = static_cast<std::uint8_t>(((parts - i) * a + i * b) / parts);
    Alphas out{};
    for (std::size_t i = 0; i < out.size(); ++i)
        out[i] = values[(bits >> (16 + 3 * i)) & 7];
    return out;
}

enum class Dxt : std::uint8_t
{
    one = 0, // the numbers of the file
    three = 1,
    five = 7,
};

void read_dxt(Image& image, bytes::Reader r, Dxt kind, bool alpha)
{
    for (std::uint32_t top = 0; top < image.height; top += 4)
        for (std::uint32_t left = 0; left < image.width; left += 4)
        {
            auto const alphas = kind == Dxt::one     ? Alphas{}
                                : kind == Dxt::three ? alphas_dxt3(r.u64())
                                                     : alphas_dxt5(r.u64());
            auto const a = r.u16();
            auto const b = r.u16();
            auto const which = r.u32();
            auto const colors = colors_of(a, b, kind == Dxt::one, alpha);
            for (std::uint32_t i = 0; i < 16; ++i)
            {
                auto const x = left + i % 4;
                auto const y = top + i / 4;
                if (x >= image.width || y >= image.height)
                    continue;
                auto pixel = colors[(which >> (2 * i)) & 3];
                if (kind != Dxt::one)
                    pixel[3] = alphas[i];
                std::ranges::copy(pixel, image.pixels.begin() + (std::ptrdiff_t{y} * image.width + x) * 4);
            }
        }
}

// A byte for each pixel, its colour; then the alphas, 1, 4 or 8 bits for each. The palette's own fourth byte is not one.
void read_palette(Image& image, std::span<const std::uint8_t> palette, std::span<const std::uint8_t> data, std::size_t depth)
{
    auto const count = image.pixels.size() / 4;
    auto const alphas = data.subspan(count);
    unsigned const most = (1U << depth) - 1;
    for (std::size_t i = 0; i < count; ++i)
    {
        auto const* const color = &palette[std::size_t{data[i]} * 4];
        auto* const to = &image.pixels[i * 4];
        to[0] = color[2];
        to[1] = color[1];
        to[2] = color[0];
        to[3] = depth == 0 ? std::uint8_t{255}
                           : static_cast<std::uint8_t>(((alphas[i * depth / 8] >> (i * depth % 8)) & most) * (255 / most));
    }
}

void read_raw(Image& image, std::span<const std::uint8_t> data, bool alpha)
{
    for (std::size_t at = 0; at < image.pixels.size(); at += 4)
    {
        image.pixels[at] = data[at + 2];
        image.pixels[at + 1] = data[at + 1];
        image.pixels[at + 2] = data[at];
        image.pixels[at + 3] = alpha ? data[at + 3] : std::uint8_t{255};
    }
}

} // namespace

cm::expected<Image, std::string> read_blp(std::span<const std::uint8_t> bytes)
{
    auto const fail = [](std::string what) { return cm::unexpected("BLP: " + std::move(what)); };
    bytes::Reader r{bytes};
    auto const found = r.u32();
    auto const type = r.u32();
    auto const encoding = r.u8();
    auto const depth = r.u8(); // bits of alpha
    auto const kind = r.u8();
    r.skip(1); // whether the smaller sizes are there
    auto const width = r.u32();
    auto const height = r.u32();
    auto const at = r.u32(); // the largest size; 15 others follow
    r.skip(60);
    auto const size = r.u32();
    if (!r.ok() || bytes.size() < header_size)
        return fail("shorter than its header");
    if (found != magic || type != 1)
        return fail("not a BLP2 picture");
    if (width == 0 || height == 0 || width > max_blp_side || height > max_blp_side)
        return fail(std::format("{} x {} pixels", width, height));
    if (at > bytes.size() || size > bytes.size() - at)
        return fail("truncated");
    auto const data = bytes.subspan(at, size);
    auto const pixels = std::size_t{width} * height;
    // Before any memory is taken.
    auto const whole = [&](std::size_t needed) { return data.size() >= needed; };

    switch (encoding)
    {
    case with_palette:
    {
        if (depth != 0 && depth != 1 && depth != 4 && depth != 8)
            return fail(std::format("{} bits of alpha", depth));
        if (bytes.size() < header_size + palette_size || !whole(pixels + (pixels * depth + 7) / 8))
            return fail("truncated");
        Image out{width, height};
        read_palette(out, bytes.subspan(header_size, palette_size), data, depth);
        return out;
    }
    case dxt:
    {
        auto const as = static_cast<Dxt>(kind);
        if (as != Dxt::one && as != Dxt::three && as != Dxt::five)
            return fail(std::format("compressed in a way we do not read ({})", kind));
        auto const blocks = ((std::size_t{width} + 3) / 4) * ((std::size_t{height} + 3) / 4);
        if (!whole(blocks * (as == Dxt::one ? 8 : 16)))
            return fail("truncated");
        Image out{width, height};
        read_dxt(out, bytes::Reader{data}, as, depth != 0);
        return out;
    }
    case raw:
    {
        if (!whole(pixels * 4))
            return fail("truncated");
        Image out{width, height};
        read_raw(out, data, depth != 0);
        return out;
    }
    default: return fail(std::format("stored in a way we do not read ({})", encoding));
    }
}

} // namespace cm::extract
