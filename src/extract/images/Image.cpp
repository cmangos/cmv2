// SPDX-License-Identifier: MIT
#include "extract/images/Image.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <queue>
#include <utility>

namespace cm::extract
{

namespace
{

std::uint8_t to_byte(double value)
{
    return static_cast<std::uint8_t>(std::clamp(std::lround(value), 0L, 255L));
}

// One pixel over another, both with their alpha.
void blend(std::uint8_t* to, std::uint8_t const* from)
{
    if (from[3] == 0) // nothing, and nothing to divide by when both are transparent
        return;
    if (from[3] == 255)
    {
        std::copy_n(from, 4, to);
        return;
    }
    auto const over = static_cast<double>(from[3]) / 255.0;
    auto const under = static_cast<double>(to[3]) / 255.0;
    auto const both = over + under * (1.0 - over);
    for (int c = 0; c < 3; ++c)
        to[c] = to_byte((static_cast<double>(from[c]) * over + static_cast<double>(to[c]) * under * (1.0 - over)) / both);
    to[3] = to_byte(both * 255.0);
}

} // namespace

void lay(Image& to, Image const& from, std::uint32_t width, std::uint32_t height, std::int64_t x, std::int64_t y)
{
    auto const first = [](std::int64_t at) { return std::max<std::int64_t>(0, -at); };
    auto const end_x = std::min<std::int64_t>(std::min(width, from.width), std::int64_t{to.width} - x);
    auto const end_y = std::min<std::int64_t>(std::min(height, from.height), std::int64_t{to.height} - y);
    for (auto row = first(y); row < end_y; ++row)
        for (auto column = first(x); column < end_x; ++column)
            blend(&to.pixels[static_cast<std::size_t>((y + row) * to.width + x + column) * 4],
                  &from.pixels[static_cast<std::size_t>(row * from.width + column) * 4]);
}

Image cropped(Image const& from, std::uint32_t width, std::uint32_t height)
{
    Image out{std::min(width, from.width), std::min(height, from.height)};
    for (std::size_t row = 0; row < out.height; ++row)
        std::copy_n(from.pixels.begin() + static_cast<std::ptrdiff_t>(row * from.width * 4), std::size_t{out.width} * 4,
                    out.pixels.begin() + static_cast<std::ptrdiff_t>(row * out.width * 4));
    return out;
}

Image reduced(Image const& from, std::uint32_t width, std::uint32_t height)
{
    Image out{width, height};
    if (width == 0 || height == 0)
        return out;
    // What the pixel `at` of the result covers of the source: from which to which of its pixels, and how much of each.
    struct Span
    {
        double from;
        double to;
        std::uint32_t begin;
        std::uint32_t end;

        Span(std::uint32_t at, double step, std::uint32_t size)
            : from{static_cast<double>(at) * step}, to{static_cast<double>(at + 1) * step},
              begin{static_cast<std::uint32_t>(std::floor(from))},
              end{std::min(size, static_cast<std::uint32_t>(std::ceil(to)))}
        {
        }
        [[nodiscard]] double part(std::uint32_t pixel) const
        {
            return std::max(0.0, std::min(to, static_cast<double>(pixel + 1)) - std::max(from, static_cast<double>(pixel)));
        }
    };
    auto const step_x = static_cast<double>(from.width) / static_cast<double>(width);
    auto const step_y = static_cast<double>(from.height) / static_cast<double>(height);
    for (std::uint32_t y = 0; y < height; ++y)
    {
        Span const rows{y, step_y, from.height};
        for (std::uint32_t x = 0; x < width; ++x)
        {
            Span const columns{x, step_x, from.width};
            std::array<double, 3> color{}; // each as much as it is opaque
            double alpha = 0.0;
            double area = 0.0;
            for (auto row = rows.begin; row < rows.end; ++row)
                for (auto column = columns.begin; column < columns.end; ++column)
                {
                    auto const weight = columns.part(column) * rows.part(row);
                    auto const* const pixel = &from.pixels[(std::size_t{row} * from.width + column) * 4];
                    auto const a = static_cast<double>(pixel[3]);
                    for (std::size_t c = 0; c < 3; ++c)
                        color[c] += static_cast<double>(pixel[c]) * a * weight;
                    alpha += a * weight;
                    area += weight;
                }
            if (alpha <= 0.0 || area <= 0.0)
                continue;
            auto* const pixel = &out.pixels[(std::size_t{y} * width + x) * 4];
            for (std::size_t c = 0; c < 3; ++c)
                pixel[c] = to_byte(color[c] / alpha);
            pixel[3] = to_byte(alpha / area);
        }
    }
    return out;
}

Image scaled(Image from, double scale)
{
    auto const size = [scale](std::uint32_t of) {
        return std::clamp(static_cast<std::uint32_t>(std::lround(static_cast<double>(of) * scale)), 1U, std::max(of, 1U));
    };
    auto const width = size(from.width);
    auto const height = size(from.height);
    return width == from.width && height == from.height ? std::move(from) : reduced(from, width, height);
}

bool opaque(Image const& image) noexcept
{
    for (std::size_t at = 3; at < image.pixels.size(); at += 4)
        if (image.pixels[at] != 255)
            return false;
    return true;
}

namespace
{

// The colours are first brought to 5 bits for each of red, green and blue: 32768 cells, each the mean of what falls in it.
constexpr std::size_t cells = 32768;
std::size_t cell_of(std::uint8_t const* pixel)
{
    return (static_cast<std::size_t>(pixel[0] >> 3) << 10) | (static_cast<std::size_t>(pixel[1] >> 3) << 5) |
           static_cast<std::size_t>(pixel[2] >> 3);
}

using Color = std::array<std::uint8_t, 3>;
struct Cell
{
    std::size_t cell = 0;
    Color color{};
    std::uint64_t count = 0;
};

struct Sum
{
    std::array<std::uint64_t, 3> color{};
    std::uint64_t count = 0;

    void add(std::uint8_t const* of, std::uint64_t times)
    {
        for (std::size_t c = 0; c < 3; ++c)
            color[c] += of[c] * times;
        count += times;
    }
    [[nodiscard]] Color mean() const
    {
        Color out{};
        for (std::size_t c = 0; c < 3; ++c)
            out[c] = static_cast<std::uint8_t>((color[c] + count / 2) / count);
        return out;
    }
};

// Some of the cells, that will have one colour.
struct Box
{
    std::size_t begin = 0;
    std::size_t end = 0;
    std::uint64_t count = 0;
    std::size_t widest = 0; // of red, green and blue, the one that varies the most
    int range = 0;          // and by how much

    Box(std::vector<Cell> const& of, std::size_t b, std::size_t e) : begin{b}, end{e}
    {
        Color low{255, 255, 255};
        Color high{};
        for (auto i = begin; i < end; ++i)
        {
            count += of[i].count;
            for (std::size_t c = 0; c < 3; ++c)
            {
                low[c] = std::min(low[c], of[i].color[c]);
                high[c] = std::max(high[c], of[i].color[c]);
            }
        }
        for (std::size_t const c : {1U, 2U, 0U}) // equal: green, then blue
            if (high[c] - low[c] > range)
            {
                range = high[c] - low[c];
                widest = c;
            }
    }
};

} // namespace

Indexed indexed(Image const& image, std::uint32_t colors)
{
    colors = std::clamp(colors, 2U, 256U);
    std::vector<Sum> sums(cells); // not on the stack: a thread's may be of 512 KiB
    for (std::size_t at = 0; at < image.pixels.size(); at += 4)
        sums[cell_of(&image.pixels[at])].add(&image.pixels[at], 1);
    std::vector<Cell> used;
    for (std::size_t cell = 0; cell < cells; ++cell)
        if (sums[cell].count != 0)
            used.push_back({cell, sums[cell].mean(), sums[cell].count});

    std::vector<Box> boxes;
    if (used.size() <= colors)
        for (std::size_t i = 0; i < used.size(); ++i)
            boxes.emplace_back(used, i, i + 1);
    else
    {
        // The box that varies the most is cut in two halves of as many pixels, until there are enough.
        auto const less = [](Box const& a, Box const& b) { return a.range < b.range; };
        std::priority_queue<Box, std::vector<Box>, decltype(less)> queue{less};
        queue.emplace(used, 0, used.size());
        while (queue.size() < colors)
        {
            auto const box = queue.top();
            if (box.end - box.begin < 2 || box.range == 0)
                break;
            queue.pop();
            std::sort(used.begin() + static_cast<std::ptrdiff_t>(box.begin), used.begin() + static_cast<std::ptrdiff_t>(box.end),
                      [c = box.widest](Cell const& a, Cell const& b) { return a.color[c] < b.color[c]; });
            auto cut = box.begin;
            std::uint64_t before = 0;
            do
                before += used[cut++].count;
            while (before < box.count / 2 && cut + 1 < box.end);
            queue.emplace(used, box.begin, cut);
            queue.emplace(used, cut, box.end);
        }
        for (; !queue.empty(); queue.pop())
            boxes.push_back(queue.top());
    }

    Indexed out;
    std::vector<std::uint8_t> color_of(cells);
    for (std::size_t i = 0; i < boxes.size(); ++i)
    {
        Sum sum;
        for (auto j = boxes[i].begin; j < boxes[i].end; ++j)
        {
            sum.add(used[j].color.data(), used[j].count);
            color_of[used[j].cell] = static_cast<std::uint8_t>(i);
        }
        auto const mean = sum.mean();
        out.palette.insert(out.palette.end(), mean.begin(), mean.end());
    }
    out.pixels.reserve(image.pixels.size() / 4);
    for (std::size_t at = 0; at < image.pixels.size(); at += 4)
        out.pixels.push_back(color_of[cell_of(&image.pixels[at])]);
    return out;
}

} // namespace cm::extract
