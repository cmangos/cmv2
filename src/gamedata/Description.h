// SPDX-License-Identifier: MIT
// How a table of client.db is described: a structure, and its columns by the names they have in the database.
//
//     struct ChrRace
//     {
//         std::uint32_t id = 0;
//         std::uint32_t flags = 0;
//         std::uint8_t required_expansion = 0;
//         std::string_view name;
//
//         static constexpr auto table()
//         {
//             return describe("dbc_chr_races", column<&ChrRace::flags>("Flags"),
//                             column<&ChrRace::required_expansion>("Required_expansion").nullable(), column<&ChrRace::name>("Name_lang"));
//         }
//     };
//
// Nothing else is to be written for a table: ClientData::read<ChrRace>() reads it. `id` is always there and always filled.
//
// - A member may be an integer, an enum, a bool, a float, a double or a std::string_view, or an std::array of them:
//   column<&Row::items>("ItemID") is then ItemID_0, ItemID_1...
// - An integer may be narrower than what the client has: a value that does not fit is an error when the table is read.
// - A text that exists in several languages is described as any other: it is found in the table's `_locale`.
// - nullable(): a version of the game has not got the column; the member then keeps the value the structure gives it.
#pragma once

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>

namespace cm::gamedata
{

enum class Kind : std::uint8_t
{
    integer,
    real,
    text,
};

struct Column
{
    std::string_view name;
    Kind kind = Kind::integer;
    bool may_lack = false;  // nullable()
    std::uint32_t count = 0; // of an array; 0: a single value

    // Writes the value in the member of a row, at this place of its array. That of `kind` only is there. False: it does not fit.
    bool (*put_integer)(void* row, std::size_t at, std::int64_t value) = nullptr;
    void (*put_real)(void* row, std::size_t at, double value) = nullptr;
    void (*put_text)(void* row, std::size_t at, std::string_view value) = nullptr;

    [[nodiscard]] constexpr Column nullable() const
    {
        auto out = *this;
        out.may_lack = true;
        return out;
    }
};

namespace detail
{

template <class T>
struct MemberOf;
template <class R, class T>
struct MemberOf<T R::*>
{
    using Row = R;
    using Type = T;
};

template <class T>
struct Values
{
    using Type = T;
    static constexpr std::uint32_t count = 0;
    static T& at(T& member, std::size_t) noexcept { return member; }
};
template <class T, std::size_t N>
struct Values<std::array<T, N>>
{
    using Type = T;
    static constexpr std::uint32_t count = N;
    static T& at(std::array<T, N>& member, std::size_t i) noexcept { return member[i]; }
};

template <auto Member>
auto& value_at(void* row, std::size_t at) noexcept
{
    using Its = MemberOf<decltype(Member)>;
    return Values<typename Its::Type>::at(static_cast<typename Its::Row*>(row)->*Member, at);
}

template <class T>
bool fits(T& out, std::int64_t value) noexcept
{
    if constexpr (std::is_enum_v<T>)
    {
        std::underlying_type_t<T> number{};
        if (!fits(number, value))
            return false;
        out = static_cast<T>(number);
        return true;
    }
    else if constexpr (std::same_as<T, bool>)
    {
        out = value != 0;
        return value == 0 || value == 1;
    }
    else
    {
        if (!std::in_range<T>(value))
            return false;
        out = static_cast<T>(value);
        return true;
    }
}

} // namespace detail

template <auto Member>
constexpr Column column(std::string_view name)
{
    using Each = detail::Values<typename detail::MemberOf<decltype(Member)>::Type>;
    using T = typename Each::Type;
    Column out;
    out.name = name;
    out.count = Each::count;
    if constexpr (std::same_as<T, std::string_view>)
    {
        out.kind = Kind::text;
        out.put_text = [](void* row, std::size_t at, std::string_view value) { detail::value_at<Member>(row, at) = value; };
    }
    else if constexpr (std::floating_point<T>)
    {
        out.kind = Kind::real;
        out.put_real = [](void* row, std::size_t at, double value) { detail::value_at<Member>(row, at) = static_cast<T>(value); };
    }
    else
    {
        static_assert(std::integral<T> || std::is_enum_v<T>, "a column is a number, a text, or an array of them");
        out.kind = Kind::integer;
        out.put_integer = [](void* row, std::size_t at, std::int64_t value) {
            return detail::fits(detail::value_at<Member>(row, at), value);
        };
    }
    return out;
}

template <std::size_t N>
struct Description
{
    std::string_view name; // of the table in client.db
    std::array<Column, N> columns;
};

template <std::same_as<Column>... Columns>
constexpr auto describe(std::string_view table, Columns... columns)
{
    return Description<sizeof...(Columns)>{table, {columns...}};
}

template <class Row>
concept Described = std::default_initializable<Row> && std::same_as<decltype(Row::id), std::uint32_t> && requires {
    { std::span<const Column>{Row::table().columns} };
    { Row::table().name } -> std::convertible_to<std::string_view>;
};

} // namespace cm::gamedata
