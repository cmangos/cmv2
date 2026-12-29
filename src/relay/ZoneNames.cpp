// SPDX-License-Identifier: MIT
#include "relay/ZoneNames.h"

#include "gamedata/ClientData.h"

#include <cm/link/Text.h>

#include <set>
#include <utility>

namespace cm::relay
{

namespace
{

struct Area
{
    std::uint32_t id = 0;
    std::uint32_t parent = 0; // 0: it is a zone
    std::string_view name{};

    static constexpr auto table()
    {
        using namespace gamedata;
        return describe("dbc_area_table", column<&Area::parent>("ParentAreaID"), column<&Area::name>("AreaName_lang"));
    }
};

} // namespace

ZoneNames::ZoneNames(std::vector<Language> languages) : m_languages(std::move(languages))
{
    for (auto& language : m_languages)
        for (auto& [zone, name] : language)
            name = link::fold_case(name);
}

cm::expected<ZoneNames, std::string> ZoneNames::read(std::filesystem::path const& client_data, link::Expansion version)
{
    std::vector<std::string> locales{"enUS"};
    std::vector<Language> languages;
    for (std::size_t i = 0; i < locales.size(); ++i)
    {
        auto client = gamedata::ClientData::open(client_data, version, locales[i]);
        if (!client)
            return cm::unexpected(client.error());
        if (i == 0)
            locales.assign(client->languages().begin(), client->languages().end());
        auto const areas = client->read<Area>();
        if (!areas)
            return cm::unexpected(areas.error());
        auto& its = languages.emplace_back();
        for (auto const& area : areas->rows())
            if (area.parent == 0 && !area.name.empty())
                its.emplace(area.id, area.name);
    }
    return ZoneNames{std::move(languages)};
}

std::vector<std::uint32_t> ZoneNames::with(std::string_view part, std::optional<std::size_t> language) const
{
    auto const wanted = link::fold_case(part);
    std::set<std::uint32_t> out;
    for (std::size_t i = 0; i < m_languages.size(); ++i)
        if (!language || *language == i)
            for (auto const& [zone, name] : m_languages[i])
                if (name.find(wanted) != std::string::npos)
                    out.insert(zone);
    return {out.begin(), out.end()};
}

} // namespace cm::relay
