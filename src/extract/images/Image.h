// SPDX-License-Identifier: MIT
// A picture in memory, and what is done to it before it is written: laid on another, made smaller, brought to few colours.
#pragma once

#include <cstdint>
#include <vector>

namespace cm::extract
{

struct Image
{
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> pixels; // red, green, blue, alpha (255: opaque); by rows, from the top

    Image() = default;
    Image(std::uint32_t w, std::uint32_t h) : width{w}, height{h}, pixels(std::size_t{w} * h * 4) {} // all transparent
};

// Lays the top left corner of `from` (width × height of it at most) at (x, y) of `to`; what is out of it is lost.
void lay(Image& to, Image const& from, std::uint32_t width, std::uint32_t height, std::int64_t x, std::int64_t y);

// Its top left corner. No larger than it.
[[nodiscard]] Image cropped(Image const& from, std::uint32_t width, std::uint32_t height);

// Smaller (never larger), each pixel the mean of those it covers.
[[nodiscard]] Image reduced(Image const& from, std::uint32_t width, std::uint32_t height);
// By a factor of 0 to 1; at least one pixel.
[[nodiscard]] Image scaled(Image from, double scale);

[[nodiscard]] bool opaque(Image const& image) noexcept;

// An opaque picture brought to `colors` colours at most (2 to 256), chosen by median cut.
struct Indexed
{
    std::vector<std::uint8_t> palette; // red, green, blue
    std::vector<std::uint8_t> pixels;  // one byte each: its colour
};
[[nodiscard]] Indexed indexed(Image const& image, std::uint32_t colors);

} // namespace cm::extract
