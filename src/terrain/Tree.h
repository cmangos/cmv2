// SPDX-License-Identifier: MIT
// A tree of boxes over many things (the triangles of a model, the models of a map): what a segment may touch is found without looking at
// the rest. Written in the files of the scenery (Scenery.h) and walked where it lies, without being read nor copied.
//
//   node   6 x u16 its box (the least x, y and z, then the greatest) in steps of the tree's frame, rounded outwards;
//          u32 link: with its highest bit, a leaf: 4 bits, how many things less one, 27 bits, the first of them; else the number of its
//          second child. Its first child is the node after it
//   frame  3 x f32 the least x, y and z of all; 3 x f32 how long a step is
#pragma once

#include "terrain/Format.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>
#include <utility>
#include <vector>

namespace cm::terrain
{

// Little-endian, at any place. The caller knows that it is there.
template <class T>
[[nodiscard]] inline T load(std::uint8_t const* at) noexcept
{
    std::array<std::uint8_t, sizeof(T)> bytes;
    std::memcpy(bytes.data(), at, sizeof(T));
    if constexpr (std::endian::native == std::endian::big)
        std::ranges::reverse(bytes);
    return std::bit_cast<T>(bytes);
}

struct Vec
{
    double x = 0;
    double y = 0;
    double z = 0;
};
[[nodiscard]] constexpr Vec operator+(Vec const& a, Vec const& b) noexcept { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
[[nodiscard]] constexpr Vec operator-(Vec const& a, Vec const& b) noexcept { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
[[nodiscard]] constexpr Vec operator*(Vec const& a, double by) noexcept { return {a.x * by, a.y * by, a.z * by}; }
[[nodiscard]] constexpr double dot(Vec const& a, Vec const& b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }
[[nodiscard]] constexpr Vec cross(Vec const& a, Vec const& b) noexcept
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

inline constexpr std::size_t node_size = 16;
inline constexpr std::size_t frame_size = 24;
inline constexpr std::uint32_t leaf_bit = 0x80000000;
inline constexpr std::uint32_t max_things = 1U << 27;
inline constexpr std::size_t max_depth = 64; // of a tree: how much a walk keeps

struct Frame
{
    std::array<float, 3> least{};
    std::array<float, 3> step{};
};
[[nodiscard]] inline Frame frame_at(std::uint8_t const* at) noexcept
{
    Frame out;
    for (std::size_t i = 0; i < 3; ++i)
    {
        out.least[i] = load<float>(at + i * 4);
        out.step[i] = load<float>(at + 12 + i * 4);
    }
    return out;
}

struct Tree
{
    Frame frame;
    std::vector<std::uint8_t> nodes;  // empty: nothing in it
    std::vector<std::uint32_t> order; // the things as its leaves have them: write them so
};
// `most`: in a leaf, 16 at most. The boxes are finite. The same boxes give the same tree.
[[nodiscard]] Tree make_tree(std::span<const Box> boxes, std::uint32_t most);

// Whether a walk of it stays in it, and among so many things.
[[nodiscard]] bool good_tree(std::span<const std::uint8_t> nodes, Frame const& frame, std::size_t things) noexcept;

// look(first, count) for each leaf that the segment from `from` along `along` may touch before `until` (from 0, at its start, to 1, at its
// end), the nearest first or nearly; look() may lower `until`. It answers true to stop there.
template <class Look>
void walk(std::uint8_t const* nodes, Frame const& frame, Vec const& from, Vec const& along, double const& until, Look&& look)
{
    std::array const start{from.x, from.y, from.z};
    std::array const way{along.x, along.y, along.z};
    std::array<double, 3> at{};
    std::array<double, 3> per{};
    for (std::size_t i = 0; i < 3; ++i)
    {
        auto const step = static_cast<double>(frame.step[i]);
        at[i] = (start[i] - static_cast<double>(frame.least[i])) / step;
        auto const steps = way[i] / step;
        per[i] = 1 / (std::abs(steps) < 1e-30 ? 1e-30 : steps); // never a 0 times an infinity
    }
    constexpr double never = std::numeric_limits<double>::infinity();
    auto const enters = [&](std::uint32_t node) {
        auto const* const box = nodes + std::size_t{node} * node_size;
        double first = 0;
        double last = until;
        for (std::size_t i = 0; i < 3; ++i)
        {
            auto const a = (load<std::uint16_t>(box + i * 2) - at[i]) * per[i];
            auto const b = (load<std::uint16_t>(box + 6 + i * 2) - at[i]) * per[i];
            first = std::max(first, std::min(a, b));
            last = std::min(last, std::max(a, b));
        }
        return first <= last ? first : never;
    };
    struct Later
    {
        std::uint32_t node;
        double enters;
    };
    std::array<Later, max_depth> later; // NOLINT(cppcoreguidelines-pro-type-member-init): 1 kB, for nothing
    std::size_t waiting = 0;
    std::uint32_t node = 0;
    if (enters(0) == never)
        return;
    for (;;)
    {
        auto const link = load<std::uint32_t>(nodes + std::size_t{node} * node_size + 12);
        if ((link & leaf_bit) == 0)
        {
            Later one{node + 1, enters(node + 1)};
            Later other{link, enters(link)};
            if (other.enters < one.enters)
                std::swap(one, other);
            if (other.enters != never)
                later[waiting++] = other;
            if (one.enters != never)
            {
                node = one.node;
                continue;
            }
        }
        else if (look(link & (max_things - 1), (link >> 27 & 0xF) + 1))
            return;
        do
        {
            if (waiting == 0)
                return;
            --waiting;
        } while (later[waiting].enters > until);
        node = later[waiting].node;
    }
}

} // namespace cm::terrain
