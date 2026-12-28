// SPDX-License-Identifier: MIT
#include "extract/client/Table.h"

#include <cm/bytes/Reader.h>

namespace cm::extract
{

namespace
{

constexpr std::size_t table_header = 20;
constexpr std::uint32_t table_magic = 0x43424457; // "WDBC"

} // namespace

cm::expected<Table, std::string> Table::parse(std::span<const std::uint8_t> bytes)
{
    bytes::Reader r{bytes};
    auto const magic = r.u32();
    Table out;
    out.m_records = r.u32();
    auto const fields = r.u32();
    out.m_record_size = r.u32();
    auto const strings = r.u32();
    if (!r.ok() || magic != table_magic)
        return cm::unexpected(std::string{"not a WDBC file"});
    if (table_header + std::uint64_t{out.m_records} * out.m_record_size + strings != bytes.size())
        return cm::unexpected(std::string{"damaged (its size is not its header's)"});
    if (fields > out.m_record_size || (out.m_records != 0 && out.m_record_size == 0)) // CharBaseInfo has 2 bytes
        return cm::unexpected(std::string{"damaged (its records)"});
    out.m_bytes = bytes;
    out.m_strings = bytes.size() - strings;
    return out;
}

std::uint32_t Table::u32(std::uint32_t record, std::uint32_t word) const noexcept
{
    if (record >= m_records || std::uint64_t{word} * 4 + 4 > m_record_size)
        return 0;
    bytes::Reader r{m_bytes.subspan(table_header + std::size_t{record} * m_record_size + std::size_t{word} * 4)};
    return r.u32();
}

std::string_view Table::string(std::uint32_t record, std::uint32_t word) const noexcept
{
    auto const at = u32(record, word);
    if (at >= m_bytes.size() - m_strings)
        return {};
    bytes::Reader r{m_bytes.subspan(m_strings + at)};
    return r.cstring(r.remaining()); // some descriptions of spells are over 1200 bytes
}

} // namespace cm::extract
