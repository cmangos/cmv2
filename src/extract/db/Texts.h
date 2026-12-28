// SPDX-License-Identifier: MIT
// The strings of a table of the client, whatever their length, checked: one that is out of the file, does not end or is
// not UTF-8 is an error, never an empty string. And the language of its localized texts.
#pragma once

#include "extract/client/ClientFiles.h"

#include <string>
#include <string_view>

namespace cm::extract::db
{

class Strings
{
public:
    explicit Strings(std::span<const std::uint8_t> table) noexcept; // a file Table::parse accepted; kept by the caller
    [[nodiscard]] cm::expected<std::string_view, std::string> at(std::uint32_t offset) const;

private:
    std::span<const std::uint8_t> m_block;
};

struct Language
{
    std::string name;       // "frFR"
    std::uint16_t slot = 0; // where its texts are among those of a localized one
};

// The client's language, by its directory in Data. 1.12.1 has none: the language is then the one its zones are named in
// (AreaTable), as are found the texts of a language we have no place for.
[[nodiscard]] cm::expected<Language, std::string> language_of(ClientFiles const& client);

} // namespace cm::extract::db
