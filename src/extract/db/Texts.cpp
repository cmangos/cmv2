// SPDX-License-Identifier: MIT
#include "extract/db/Texts.h"

#include "extract/client/Table.h"
#include "extract/db/Tables.h"

#include <cm/bytes/Reader.h>
#include <cm/link/Text.h>

#include <algorithm>
#include <array>

namespace cm::extract::db
{

namespace
{

// The clients' order; enGB reads the texts of enUS.
constexpr std::array<std::string_view, 9> languages = {"enUS", "koKR", "frFR", "deDE", "zhCN", "zhTW", "esES", "esMX", "ruRU"};
constexpr std::uint16_t area_name = 11; // the word of AreaTable where its names begin, in the three versions

// Where the names of the zones are.
cm::expected<std::uint16_t, std::string> measured_slot(ClientFiles const& client)
{
    constexpr std::string_view file = "DBFilesClient\\AreaTable.dbc";
    auto const fail = [](std::string const& why) { return cm::unexpected("cannot tell the client's language: " + why); };
    auto const bytes = client.read(file);
    if (!bytes)
        return fail(bytes.error());
    auto const table = Table::parse(*bytes);
    if (!table)
        return fail(std::string{file} + ": " + table.error());
    std::vector<std::uint32_t> named(languages_of(client.expansion()));
    for (std::uint32_t record = 0; record < table->records(); ++record)
        for (std::uint32_t slot = 0; slot < named.size(); ++slot)
            named[slot] += table->string(record, area_name + slot).empty() ? 0 : 1;
    auto const most = std::ranges::max_element(named);
    if (*most == 0)
        return fail("its zones have no name");
    if (std::ranges::count(named, *most) > 1)
        return fail("its zones are named in several");
    return static_cast<std::uint16_t>(most - named.begin());
}

} // namespace

Strings::Strings(std::span<const std::uint8_t> table) noexcept
{
    bytes::Reader r{table};
    r.skip(16);
    m_block = table.last(std::min<std::size_t>(r.u32(), table.size()));
}

cm::expected<std::string_view, std::string> Strings::at(std::uint32_t offset) const
{
    if (offset == 0)
        return std::string_view{};
    auto const fail = [&](char const* why) { return cm::unexpected("the string at " + std::to_string(offset) + why); };
    if (offset >= m_block.size())
        return fail(" is out of the file");
    bytes::Reader r{m_block.subspan(offset)};
    auto const found = r.cstring(m_block.size());
    if (!r.ok())
        return fail(" does not end");
    if (!link::is_valid_text(found))
        return fail(" is not UTF-8");
    return found;
}

cm::expected<Language, std::string> language_of(ClientFiles const& client)
{
    auto const& name = client.locale();
    auto const known = std::ranges::find(languages, name == "enGB" ? "enUS" : std::string_view{name});
    if (known != languages.end())
        return Language{name, static_cast<std::uint16_t>(known - languages.begin())};
    auto const slot = measured_slot(client);
    if (!slot)
        return cm::unexpected(slot.error());
    if (!name.empty())
        return Language{name, *slot};
    if (*slot >= languages.size())
        return cm::unexpected("the client's language is not one we know (its number: " + std::to_string(*slot) + ")");
    return Language{std::string{languages[*slot]}, *slot};
}

} // namespace cm::extract::db
