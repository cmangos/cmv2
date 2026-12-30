// SPDX-License-Identifier: MIT
#include "terrain/Tree.h"

#include <cmath>
#include <numeric>

namespace cm::terrain
{

namespace
{

constexpr float infinite = std::numeric_limits<float>::infinity();

Box nothing()
{
    return {{infinite, infinite, infinite}, {-infinite, -infinite, -infinite}};
}
void add(Box& to, Box const& box)
{
    for (int i = 0; i < 3; ++i)
    {
        to.min[i] = std::min(to.min[i], box.min[i]);
        to.max[i] = std::max(to.max[i], box.max[i]);
    }
}
double skin_of(Box const& box) // half of it
{
    auto const side = [&](int i) { return std::max(0.0, static_cast<double>(box.max[i]) - static_cast<double>(box.min[i])); };
    return side(0) * side(1) + side(1) * side(2) + side(2) * side(0);
}
double middle_of(Box const& box, int axis)
{
    return static_cast<double>(box.min[axis]) + static_cast<double>(box.max[axis]); // twice it
}

class Maker
{
public:
    Maker(std::span<const Box> boxes, std::uint32_t most) : m_boxes{boxes}, m_most{most}
    {
        out.order.resize(boxes.size());
        std::iota(out.order.begin(), out.order.end(), 0U);
        if (boxes.empty())
            return;
        auto all = nothing();
        for (auto const& box : boxes)
            add(all, box);
        for (std::size_t i = 0; i < 3; ++i)
        {
            constexpr double steps = 65000; // of 65535: what the rounding outwards takes
            constexpr double least_step = 1e-4;
            out.frame.least[i] = all.min[i];
            out.frame.step[i] = static_cast<float>(std::max(least_step, (static_cast<double>(all.max[i]) - static_cast<double>(all.min[i])) / steps));
        }
        make(0, boxes.size(), 0);
    }
    Tree out;

private:
    void make(std::size_t from, std::size_t to, std::size_t depth)
    {
        auto const things = std::span{out.order}.subspan(from, to - from);
        auto box = nothing();
        for (auto const thing : things)
            add(box, m_boxes[thing]);
        auto const node = out.nodes.size();
        out.nodes.resize(node + node_size);
        auto const put = [&](std::size_t at, std::uint32_t value, std::size_t size) {
            for (std::size_t b = 0; b < size; ++b)
                out.nodes[node + at + b] = static_cast<std::uint8_t>(value >> (8 * b));
        };
        for (std::size_t i = 0; i < 3; ++i)
        {
            auto const steps = [&](float value) {
                return (static_cast<double>(value) - static_cast<double>(out.frame.least[i])) / static_cast<double>(out.frame.step[i]);
            };
            constexpr double more = 0.01; // what the sums of a walk lose
            put(i * 2, static_cast<std::uint32_t>(std::clamp(std::floor(steps(box.min[i]) - more), 0.0, 65535.0)), 2);
            put(6 + i * 2, static_cast<std::uint32_t>(std::clamp(std::ceil(steps(box.max[i]) + more), 0.0, 65535.0)), 2);
        }
        if (things.size() <= m_most)
        {
            put(12, leaf_bit | static_cast<std::uint32_t>(things.size() - 1) << 27 | static_cast<std::uint32_t>(from), 4);
            return;
        }
        auto const second = from + split(things, depth);
        make(from, second, depth + 1);
        put(12, static_cast<std::uint32_t>(out.nodes.size() / node_size), 4);
        make(second, to, depth + 1);
    }

    // Puts them in two parts, where a walk would have the least to look at; how many are in the first.
    std::size_t split(std::span<std::uint32_t> things, std::size_t depth) const
    {
        constexpr std::size_t bins = 16;
        auto low = std::array{std::numeric_limits<double>::max(), std::numeric_limits<double>::max(), std::numeric_limits<double>::max()};
        auto high = std::array{std::numeric_limits<double>::lowest(), std::numeric_limits<double>::lowest(), std::numeric_limits<double>::lowest()};
        for (auto const thing : things)
            for (std::size_t i = 0; i < 3; ++i)
            {
                auto const middle = middle_of(m_boxes[thing], static_cast<int>(i));
                low[i] = std::min(low[i], middle);
                high[i] = std::max(high[i], middle);
            }
        int longest = 0;
        for (int i = 1; i < 3; ++i)
            if (high[static_cast<std::size_t>(i)] - low[static_cast<std::size_t>(i)] > high[static_cast<std::size_t>(longest)] - low[static_cast<std::size_t>(longest)])
                longest = i;
        auto const in_two = [&] { // whatever they are, it goes down by half
            auto const half = things.size() / 2;
            // Sorted, though parting them would do: nth_element() leaves each half in an order of its library's own, and the file would have it.
            std::ranges::sort(things, [&](auto a, auto b) {
                auto const at = middle_of(m_boxes[a], longest);
                auto const other = middle_of(m_boxes[b], longest);
                return at != other ? at < other : a < b;
            });
            return half;
        };
        constexpr std::size_t deep = 32; // then 27 halves at most: never as deep as a walk can go
        auto const length = high[static_cast<std::size_t>(longest)] - low[static_cast<std::size_t>(longest)];
        if (depth >= deep || !(length > 0))
            return in_two();

        double best = std::numeric_limits<double>::max();
        int axis = -1;
        std::size_t last = 0; // the last bin of the first part
        auto const bin_of = [&](std::uint32_t thing, int along) {
            auto const i = static_cast<std::size_t>(along);
            return std::min(bins - 1, static_cast<std::size_t>((middle_of(m_boxes[thing], along) - low[i]) / (high[i] - low[i]) * double{bins}));
        };
        for (int along = 0; along < 3; ++along)
        {
            if (!(high[static_cast<std::size_t>(along)] > low[static_cast<std::size_t>(along)]))
                continue;
            std::array<Box, bins> box;
            box.fill(nothing());
            std::array<std::size_t, bins> count{};
            for (auto const thing : things)
            {
                auto const bin = bin_of(thing, along);
                add(box[bin], m_boxes[thing]);
                ++count[bin];
            }
            std::array<double, bins> after{};
            auto right = nothing();
            std::size_t many = 0;
            for (std::size_t bin = bins; bin-- > 1;)
            {
                add(right, box[bin]);
                many += count[bin];
                after[bin - 1] = many == 0 ? 0 : skin_of(right) * static_cast<double>(many);
            }
            auto left = nothing();
            many = 0;
            for (std::size_t bin = 0; bin + 1 < bins; ++bin)
            {
                add(left, box[bin]);
                many += count[bin];
                if (many == 0 || many == things.size())
                    continue;
                if (auto const cost = skin_of(left) * static_cast<double>(many) + after[bin]; cost < best)
                {
                    best = cost;
                    axis = along;
                    last = bin;
                }
            }
        }
        if (axis < 0)
            return in_two();
        auto const second = std::ranges::stable_partition(things, [&](auto thing) { return bin_of(thing, axis) <= last; });
        return things.size() - second.size();
    }

    std::span<const Box> m_boxes;
    std::uint32_t m_most;
};

} // namespace

Tree make_tree(std::span<const Box> boxes, std::uint32_t most)
{
    return std::move(Maker{boxes, std::clamp(most, 1U, 16U)}.out);
}

bool good_tree(std::span<const std::uint8_t> nodes, Frame const& frame, std::size_t things) noexcept
{
    for (std::size_t i = 0; i < 3; ++i)
        if (!std::isfinite(frame.least[i]) || !std::isfinite(frame.step[i]) || !(frame.step[i] > 0))
            return false;
    auto const count = nodes.size() / node_size;
    if (nodes.size() % node_size != 0 || (count == 0) != (things == 0) || count > leaf_bit)
        return false;
    // They come as a walk that would turn away from nothing meets them: a second child is right after all that is under the first.
    std::array<std::uint32_t, max_depth> seconds{};
    std::size_t open = 0;
    for (std::size_t n = 0; n < count; ++n)
    {
        auto const link = load<std::uint32_t>(nodes.data() + n * node_size + 12);
        if ((link & leaf_bit) == 0)
        {
            if (open == seconds.size() || link <= n + 1 || link >= count)
                return false;
            seconds.at(open++) = link;
            continue;
        }
        if (std::size_t{link & (max_things - 1)} + (link >> 27 & 0xF) + 1 > things)
            return false;
        if (open == 0)
            return n + 1 == count;
        if (seconds.at(--open) != n + 1)
            return false;
    }
    return count == 0;
}

} // namespace cm::terrain
