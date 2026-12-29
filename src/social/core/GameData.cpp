// SPDX-License-Identifier: MIT
#include "social/core/GameData.h"

#include "social/core/Names.h"

#include <format>

namespace cm::social
{

cm::expected<GameData, std::string> GameData::from(link::msg::SocialGameData const& message)
{
    GameData data;
    data.m_expansion = message.expansion;
    data.m_source = message.source;
    data.m_city = message.city;
    for (auto const& rule : message.channels)
    {
        GameChannel channel{rule.number, rule.flags, {}};
        for (auto const& name : rule.names)
        {
            if (name.empty())
                continue;
            channel.names.push_back(name);
            // A short name ("General", "Trade") is reserved; a pattern ("General - %s") has a space a custom
            // channel's name may not have anyway.
            if (name.find("%s") == std::string::npos)
                data.m_reserved.insert(name_key(name));
        }
        if (!data.m_channels.emplace(rule.number, std::move(channel)).second)
            return cm::unexpected(std::format("channel {} given twice", rule.number));
    }
    for (auto const zone : message.capitals)
    {
        if (zone != 0)
            data.m_capitals.insert(zone);
    }
    for (auto const zone : message.city_zones)
    {
        if (zone != 0)
            data.m_city_zones.insert(zone);
    }
    return data;
}

GameChannel const* GameData::channel(std::uint32_t number) const
{
    auto const it = m_channels.find(number);
    return it == m_channels.end() ? nullptr : &it->second;
}

} // namespace cm::social
