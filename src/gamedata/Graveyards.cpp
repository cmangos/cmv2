// SPDX-License-Identifier: MIT
#include "gamedata/Graveyards.h"

#include "gamedata/TextTable.h"

#include <algorithm>
#include <array>
#include <format>
#include <locale>
#include <sstream>
#include <utility>

namespace cm::gamedata
{

namespace
{

struct SafeLoc
{
    std::uint32_t id = 0;
    std::uint32_t map = 0;
    std::array<float, 3> at{};

    static constexpr auto table()
    {
        return describe("dbc_world_safe_locs", column<&SafeLoc::map>("Continent"), column<&SafeLoc::at>("Loc"));
    }
};

} // namespace

cm::expected<Graveyards, std::string> Graveyards::read(ClientData& client)
{
    auto const rows = client.read<SafeLoc>();
    if (!rows)
        return cm::unexpected(rows.error());
    std::vector<Graveyard> all;
    for (auto const& row : rows->rows())
        all.push_back({.id = row.id, .map = row.map, .x = row.at[0], .y = row.at[1], .z = row.at[2]});
    return Graveyards{std::move(all)};
}

cm::expected<void, std::string> Graveyards::serve(std::string_view text, link::Expansion version)
{
    decltype(m_zones) zones;
    std::istringstream lines{std::string{text}};
    std::size_t number = 0;
    for (std::string line; std::getline(lines, line);)
    {
        ++number;
        line.resize(std::min(line.find('#'), line.size()));
        std::istringstream words{line};
        words.imbue(std::locale::classic());
        std::string versions;
        if (!(words >> versions))
            continue;
        std::uint32_t zone = 0;
        std::uint32_t graveyard = 0;
        std::string whom;
        std::string rest;
        words >> zone >> graveyard >> whom;
        auto const of = text::set_of(versions, true);
        bool const both = whom == "both";
        if (!words || (words >> rest) || !of || (!both && whom != "alliance" && whom != "horde"))
            return cm::unexpected(std::format("line {}: expected \"games zone graveyard alliance|horde|both\"", number));
        auto const at = std::ranges::find(m_all, graveyard, &Graveyard::id);
        if ((*of >> static_cast<unsigned>(version) & 1U) != 0 && at != m_all.end())
            zones[zone].push_back({.graveyard = static_cast<std::size_t>(at - m_all.begin()), .alliance = both || whom == "alliance", .horde = both || whom == "horde"});
    }
    m_zones = std::move(zones);
    return {};
}

cm::expected<void, std::string> Graveyards::serve_from(std::filesystem::path const& file, link::Expansion version)
{
    auto const all = text::content(file);
    if (!all)
        return cm::unexpected(all.error());
    if (auto done = serve(*all, version); !done)
        return cm::unexpected(text::shown(file) + ", " + done.error());
    return {};
}

Graveyard const* Graveyards::nearest(std::uint32_t map, std::uint32_t zone, float x, float y, float z, link::Faction side) const
{
    Graveyard const* best = nullptr;
    float least = 0;
    auto const look = [&](Graveyard const& one) {
        auto const dx = one.x - x;
        auto const dy = one.y - y;
        auto const dz = one.z - z;
        auto const away = (dx * dx) + (dy * dy) + (dz * dz);
        if (one.map == map && (best == nullptr || away < least))
        {
            best = &one;
            least = away;
        }
    };
    if (auto const at = m_zones.find(zone); at != m_zones.end())
        for (auto const& one : at->second)
            if (side == link::Faction::horde ? one.horde : one.alliance)
                look(m_all[one.graveyard]);
    if (best == nullptr)
        for (auto const& one : m_all)
            look(one);
    return best;
}

} // namespace cm::gamedata
