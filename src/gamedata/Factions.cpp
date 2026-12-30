// SPDX-License-Identifier: MIT
#include "gamedata/Factions.h"

#include "gamedata/Named.h"

#include <algorithm>
#include <utility>

namespace cm::gamedata
{

Faction::Start Faction::start(std::uint8_t race, std::uint8_t class_id) const noexcept
{
    auto const has = [](std::uint32_t mask, std::uint8_t number) { return mask == 0 || (number >= 1 && number <= 32 && (mask >> (number - 1U) & 1U) != 0); };
    Start out;
    for (std::size_t i = 0; i < bases.size(); ++i) // the last that suits, as the clients do
        if ((races.at(i) != 0 || classes.at(i) != 0) && has(races.at(i), race) && has(classes.at(i), class_id))
            out = {.base = bases.at(i), .flags = static_cast<std::uint8_t>(flags.at(i) & 0xFFU)};
    return out;
}

Factions::Factions(Table<Faction> all, std::size_t most) : m_all(std::move(all)), m_most(most)
{
    for (auto const& row : m_all.rows())
    {
        if (row.index < 0 || static_cast<std::size_t>(row.index) >= most)
            continue;
        auto const at = static_cast<std::size_t>(row.index);
        m_by_index.resize(std::max(m_by_index.size(), at + 1));
        if (m_by_index[at] == 0)
            m_by_index[at] = row.id;
    }
}

cm::expected<Factions, std::string> Factions::read(ClientData& client)
{
    auto rows = client.read<Faction>();
    if (!rows)
        return cm::unexpected(rows.error());
    return Factions{std::move(*rows), client.version() == link::Expansion::classic ? std::size_t{64} : std::size_t{128}};
}

Faction const* Factions::at(std::uint32_t index) const noexcept
{
    return index < m_by_index.size() && m_by_index[index] != 0 ? m_all.find(m_by_index[index]) : nullptr;
}

Faction const* Factions::find(std::uint32_t id) const noexcept
{
    auto const* const row = m_all.find(id);
    return row != nullptr && row->index >= 0 && at(static_cast<std::uint32_t>(row->index)) == row ? row : nullptr;
}

std::vector<Faction const*> Factions::named(std::string_view text) const
{
    auto out = gamedata::named(m_all, text);
    std::erase_if(out, [this](Faction const* one) { return find(one->id) == nullptr; });
    return out;
}

} // namespace cm::gamedata
