// SPDX-License-Identifier: MIT
// Tables made by the tests, as the client keeps them, with values that tell where each comes from.
#pragma once

#include "extract/client/tests/ClientFixture.h"
#include "extract/db/Tables.h"

#include <cm/link/Keys.h>

#include <bit>
#include <string>

namespace cm::extract::db::test
{

using cm::extract::test::Client;

inline constexpr auto versions = {link::Expansion::classic, link::Expansion::tbc, link::Expansion::wotlk};

// A WDBC file of these records.
class TableFile
{
public:
    std::uint32_t string(std::string_view text)
    {
        auto const at = static_cast<std::uint32_t>(m_strings.size());
        m_strings.insert(m_strings.end(), text.begin(), text.end());
        m_strings.push_back(0);
        return at;
    }
    void record(std::vector<std::uint32_t> const& words)
    {
        bytes::Writer w;
        for (auto const word : words)
            w.u32(word);
        m_records.push_back(std::move(w).take());
    }
    void record(Bytes bytes) { m_records.push_back(std::move(bytes)); }
    Bytes& strings() { return m_strings; }

    [[nodiscard]] Bytes bytes(std::size_t size, std::size_t fields) const // of a record
    {
        bytes::Writer w{1U << 24};
        w.u32(0x43424457);
        w.u32(static_cast<std::uint32_t>(m_records.size()));
        w.u32(static_cast<std::uint32_t>(fields));
        w.u32(static_cast<std::uint32_t>(size));
        w.u32(static_cast<std::uint32_t>(m_strings.size()));
        for (auto const& record : m_records)
            for (std::size_t i = 0; i < size; ++i)
                w.u8(record.at(i));
        for (auto const b : m_strings)
            w.u8(b);
        return std::move(w).take();
    }

private:
    std::vector<Bytes> m_records;
    Bytes m_strings{0};
};

// The value of a column in a row, as text; `mark` tells two makings apart.
inline std::string value_of(Column const& column, link::Expansion expansion, std::uint32_t id, std::string const& mark)
{
    auto const number = static_cast<std::int64_t>(link::sha256(column.name + mark)[0]) + id * 1000 +
                        static_cast<std::int64_t>(expansion) * 100'000;
    switch (column.kind)
    {
    case Kind::u32: return std::to_string(number + 0xF0000000); // more than an i32 holds
    case Kind::i32: return std::to_string(-number);
    case Kind::byte: return std::to_string(number % 251);
    case Kind::real: return std::to_string(static_cast<double>(number) + 0.25);
    case Kind::string: return column.name + " " + std::to_string(number);
    case Kind::text: break;
    }
    return column.name + " " + std::to_string(number) + " é " + mark;
}

// The table with `rows` rows (ids from 1, where they are in the file), its texts in `slot`.
inline Bytes made(TableSpec const& spec, link::Expansion expansion, std::uint32_t rows, std::uint16_t slot, std::string const& mark)
{
    auto const version = static_cast<std::size_t>(expansion);
    TableFile file;
    for (std::uint32_t id = 1; id <= rows; ++id)
    {
        Bytes record(spec.size[version]);
        auto const put = [&](std::size_t at, std::uint32_t value) {
            for (std::size_t b = 0; b < 4; ++b)
                record.at(at + b) = static_cast<std::uint8_t>(value >> (8 * b));
        };
        if (spec.ids == Ids::in_file)
            put(0, id);
        for (bool const texts : {false, true})
            for (auto const& column : columns_of(spec, texts))
            {
                if (column.at[version] == none)
                    continue;
                auto const value = value_of(column, expansion, id, mark);
                auto const at = column.at[version] + (texts ? slot * 4U : 0U);
                switch (column.kind)
                {
                case Kind::u32:
                case Kind::i32: put(at, static_cast<std::uint32_t>(std::stoll(value))); break;
                case Kind::byte: record.at(at) = static_cast<std::uint8_t>(std::stoul(value)); break;
                case Kind::real: put(at, std::bit_cast<std::uint32_t>(std::stof(value))); break;
                case Kind::string:
                case Kind::text: put(at, file.string(value)); break;
                }
            }
        file.record(std::move(record));
    }
    return file.bytes(spec.size[version], spec.declared_fields(expansion));
}

// A client with every table. A language of 1.12.1 shows only in its texts.
inline Client made_client(link::Expansion expansion, std::string const& locale, std::uint16_t slot, std::string const& mark,
                          std::uint32_t rows = 3)
{
    Client client{expansion};
    if (expansion != link::Expansion::classic && locale != "enUS")
    {
        auto const translated = [&](std::string name) {
            for (auto at = name.find("enUS"); at != std::string::npos; at = name.find("enUS"))
                name.replace(at, 4, locale);
            return name;
        };
        std::map<std::string, std::map<std::string, cm::extract::test::Stored>> archives;
        for (auto const& [name, files] : client.archives)
            archives[translated(name)] = files;
        client.archives = std::move(archives);
        client.tables = translated(client.tables);
    }
    for (auto const& spec : tables())
        if (spec.size[static_cast<std::size_t>(expansion)] != none)
            client.table(std::string{spec.file}, made(spec, expansion, rows, slot, mark));
    return client;
}

} // namespace cm::extract::db::test
