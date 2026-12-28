// SPDX-License-Identifier: MIT
// What client.db keeps of the client's tables: which columns, and where each is in the records of the three versions.
//
// A record is a run of 32-bit words, and in a few files of bytes. A column gives the byte it begins at in 1.12.1, 2.4.3 and
// 3.3.5a; `none` where the version has not got it (the database then has NULL). The first word is the row's id, but for the
// files of one value a row, which have none: their rows are known by their number, from 0. A localized text takes one word
// for each language, then one of flags: 9 words in 1.12.1, 17 after.
//
// What only the client looks at (looks, sounds, its interface) is left out, unless the administration page shows it or the
// server refers to it.
//
// The tables are in tables/, by theme; one more is made there (Fields.h). The format of the part (parts::database,
// manifest/Manifest.h) goes up with any change here: a client.db of another format is then made anew.
#pragma once

#include <cm/link/Expansion.h>

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cm::extract::db
{

inline constexpr std::uint16_t none = 0xFFFF;

template <class T>
using PerVersion = std::array<T, link::expansion_count>; // by the value of link::Expansion

enum class Kind : std::uint8_t
{
    u32,
    i32,
    byte,
    real,
    string, // the same in every language: a file, a key
    text,   // localized: goes to the table's `_locale`
};

struct Field
{
    std::string_view name;
    Kind kind = Kind::u32;
    PerVersion<std::uint16_t> at{}; // in bytes
    PerVersion<std::uint8_t> count{1, 1, 1}; // of columns in a row: name_0, name_1...

    [[nodiscard]] constexpr Field times(std::uint8_t classic, std::uint8_t tbc, std::uint8_t wotlk) const
    {
        auto out = *this;
        out.count = {classic, tbc, wotlk};
        return out;
    }
    [[nodiscard]] constexpr Field times(std::uint8_t n) const { return times(n, n, n); }
};

enum class Ids : std::uint8_t
{
    in_file,
    row_number,
};

struct TableSpec
{
    std::string_view name; // in the database
    std::string_view file; // "Spell": DBFilesClient\Spell.dbc
    PerVersion<std::uint16_t> size; // of a record, in bytes; none: this version has not the table
    std::span<const Field> fields;
    std::uint8_t packed = 0; // how many of its fields take one byte
    Ids ids = Ids::in_file;

    [[nodiscard]] bool has_texts() const noexcept;
    // The number of fields its file declares.
    [[nodiscard]] std::uint32_t declared_fields(link::Expansion expansion) const noexcept;
    // In the database: the table of what has no language, or that of its texts.
    [[nodiscard]] std::string table(bool texts) const { return std::string{name} + (texts ? "_locale" : ""); }
};

[[nodiscard]] std::span<const TableSpec> tables();

// The languages of a localized text; its flags come after them.
[[nodiscard]] constexpr std::uint16_t languages_of(link::Expansion expansion) noexcept
{
    return expansion == link::Expansion::classic ? 8 : 16;
}

// One column of the database.
struct Column
{
    std::string name;
    Kind kind = Kind::u32;
    PerVersion<std::uint16_t> at{};
    bool nullable = false; // a version has the table without it
};

// The columns of the table (texts: of its `_locale`), in order, those in a row one by one, without the key.
[[nodiscard]] std::vector<Column> columns_of(TableSpec const& table, bool texts);

} // namespace cm::extract::db
