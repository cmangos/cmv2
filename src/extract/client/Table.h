// SPDX-License-Identifier: MIT
// A table of the client (WDBC), in any shape, bounded: its records, by their number and that of a word in them.
#pragma once

#include "extract/client/Mpq.h"

namespace cm::extract
{

class Table
{
public:
    [[nodiscard]] static cm::expected<Table, std::string> parse(std::span<const std::uint8_t> bytes); // kept by the caller

    [[nodiscard]] std::uint32_t record_size() const noexcept { return m_record_size; } // bytes
    [[nodiscard]] std::uint32_t records() const noexcept { return m_records; }
    [[nodiscard]] std::uint32_t u32(std::uint32_t record, std::uint32_t word) const noexcept; // 0 when not there
    [[nodiscard]] std::string_view string(std::uint32_t record, std::uint32_t word) const noexcept;

private:
    std::span<const std::uint8_t> m_bytes;
    std::uint32_t m_records = 0;
    std::uint32_t m_record_size = 0;
    std::size_t m_strings = 0;
};

} // namespace cm::extract
