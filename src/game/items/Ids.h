// SPDX-License-Identifier: MIT
// The numbers of the items to come: what the store gave this process and no item has yet. Drawn when an item is born; what is left when the
// process ends is skipped for good. Kept ahead of the need: an item is born at once or not at all, never waited for.
#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>

namespace cm::items
{

class Ids
{
public:
    void add(std::uint64_t first, std::uint64_t last)
    {
        if (first == 0 || last < first)
            return;
        m_ranges.push_back({first, last});
        m_left += last - first + 1;
    }
    [[nodiscard]] std::uint64_t left() const noexcept { return m_left; }

    // One id; 0: none left.
    [[nodiscard]] std::uint64_t take() { return take_run(1).value_or(0); }
    // The first of `count` ids in a row; what is before a range long enough is skipped.
    [[nodiscard]] std::optional<std::uint64_t> take_run(std::size_t count)
    {
        while (!m_ranges.empty())
        {
            auto& range = m_ranges.front();
            auto const has = range.last - range.first + 1;
            if (has < count)
            {
                m_left -= has;
                m_ranges.pop_front();
                continue;
            }
            auto const first = range.first;
            m_left -= count;
            if (has == count)
                m_ranges.pop_front();
            else
                range.first += count;
            return first;
        }
        return std::nullopt;
    }

private:
    struct Range
    {
        std::uint64_t first = 0;
        std::uint64_t last = 0;
    };
    std::deque<Range> m_ranges;
    std::uint64_t m_left = 0;
};

} // namespace cm::items
