// SPDX-License-Identifier: MIT
// How a table is described (extract/db/Tables.h), by theme: a file each. One more table: its columns, then its line in the
// list at the end of the file. One more theme: its line below and in Tables.cpp.
//
// A column is given the number of its 32-bit word in the records of 1.12.1, 2.4.3 and 3.3.5a, or the same for all three (that
// of a version that has not the table does not matter); `byte` and `at_byte` count in bytes, for the few files whose records
// are packed.
//
// The names are those the community knows these columns by (WoWDBDefs). A word that holds something else than its name
// says in a version is said there; one nobody knows is unknown_<n>.
#pragma once

#include "extract/db/Tables.h"

namespace cm::extract::db
{

[[nodiscard]] std::span<const TableSpec> spells() noexcept;
[[nodiscard]] std::span<const TableSpec> characters() noexcept;
[[nodiscard]] std::span<const TableSpec> creatures() noexcept;
[[nodiscard]] std::span<const TableSpec> items() noexcept;
[[nodiscard]] std::span<const TableSpec> world() noexcept;
[[nodiscard]] std::span<const TableSpec> rules() noexcept;
[[nodiscard]] std::span<const TableSpec> curves() noexcept;

namespace fields
{

using Word = std::uint16_t;

constexpr Word byte_of(Word word)
{
    return word == none ? none : static_cast<Word>(word * 4);
}
constexpr Field field(Kind kind, std::string_view name, Word classic, Word tbc, Word wotlk)
{
    return {name, kind, {byte_of(classic), byte_of(tbc), byte_of(wotlk)}};
}
constexpr Field u32(std::string_view name, Word c, Word t, Word w) { return field(Kind::u32, name, c, t, w); }
constexpr Field u32(std::string_view name, Word all) { return u32(name, all, all, all); }
constexpr Field i32(std::string_view name, Word c, Word t, Word w) { return field(Kind::i32, name, c, t, w); }
constexpr Field i32(std::string_view name, Word all) { return i32(name, all, all, all); }
constexpr Field real(std::string_view name, Word c, Word t, Word w) { return field(Kind::real, name, c, t, w); }
constexpr Field real(std::string_view name, Word all) { return real(name, all, all, all); }
constexpr Field string(std::string_view name, Word c, Word t, Word w) { return field(Kind::string, name, c, t, w); }
constexpr Field string(std::string_view name, Word all) { return string(name, all, all, all); }
constexpr Field text(std::string_view name, Word c, Word t, Word w) { return field(Kind::text, name, c, t, w); }
constexpr Field text(std::string_view name, Word all) { return text(name, all, all, all); }
constexpr Field at_byte(Kind kind, std::string_view name, Word classic, Word tbc, Word wotlk)
{
    return {name, kind, {classic, tbc, wotlk}};
}
constexpr Field at_byte(Kind kind, std::string_view name, Word all) { return at_byte(kind, name, all, all, all); }
constexpr Field byte(std::string_view name, Word at) { return at_byte(Kind::byte, name, at, at, at); }

} // namespace fields

} // namespace cm::extract::db
