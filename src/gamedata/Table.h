// SPDX-License-Identifier: MIT
// A table in memory: its rows one after the other, in the order of their ids, and where each id is. Nothing in it ever
// changes once it is made: any number of threads read it without a lock.
//
// Its texts are std::string_view into the table itself: they live as long as it does, moved or not, and no longer.
#pragma once

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace cm::gamedata
{

// The texts of a table, kept in a few blocks: what keep() gives stays where it is.
class Strings
{
public:
    std::string_view keep(std::string_view text);
    [[nodiscard]] std::size_t memory() const noexcept { return m_memory; }

private:
    std::vector<std::unique_ptr<char[]>> m_blocks;
    std::span<char> m_free; // of the last block
    std::size_t m_memory = 0;
};

template <class Row>
class Table
{
public:
    Table() = default;
    // One row an id: of two that have the same, the first is found.
    explicit Table(std::vector<Row> rows, Strings strings = {}) : m_rows{std::move(rows)}, m_strings{std::move(strings)}
    {
        if (!std::ranges::is_sorted(m_rows, {}, &Row::id))
            std::ranges::stable_sort(m_rows, {}, &Row::id);
        m_rows.shrink_to_fit();
        if (m_rows.empty())
            return;
        m_places.resize(std::bit_ceil(m_rows.size() * 2)); // half of it stays empty: a search is short
        m_shift = 32U - static_cast<unsigned>(std::bit_width(m_places.size() - 1));
        for (std::uint32_t row = 0; row < m_rows.size(); ++row)
        {
            auto place = first_place(m_rows[row].id);
            while (m_places[place] != 0)
                place = (place + 1) & (m_places.size() - 1);
            m_places[place] = row + 1;
        }
    }

    // The row of this id, or null. In constant time.
    [[nodiscard]] Row const* find(std::uint32_t id) const noexcept
    {
        if (m_places.empty())
            return nullptr;
        for (auto place = first_place(id); m_places[place] != 0; place = (place + 1) & (m_places.size() - 1))
            if (auto const& row = m_rows[m_places[place] - 1]; row.id == id)
                return &row;
        return nullptr;
    }

    [[nodiscard]] std::span<const Row> rows() const noexcept { return m_rows; } // by id
    [[nodiscard]] std::size_t size() const noexcept { return m_rows.size(); }
    [[nodiscard]] std::size_t memory() const noexcept // in bytes
    {
        return m_rows.capacity() * sizeof(Row) + m_places.capacity() * sizeof(std::uint32_t) + m_strings.memory();
    }

private:
    [[nodiscard]] std::size_t first_place(std::uint32_t id) const noexcept
    {
        // Ids that follow each other are spread: 2^32 divided by the golden ratio.
        return static_cast<std::uint32_t>(id * 0x9E3779B1U) >> m_shift;
    }

    std::vector<Row> m_rows;
    std::vector<std::uint32_t> m_places; // a power of two, 2 or more; the number of a row from 1, 0: empty
    unsigned m_shift = 31;               // leaves as many bits as a place takes
    Strings m_strings;
};

} // namespace cm::gamedata
