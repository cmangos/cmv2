// SPDX-License-Identifier: MIT
#include "gamedata/GameChannels.h"

#include "gamedata/ClientData.h"

#include <cm/link/Text.h>

#include <algorithm>
#include <format>
#include <utility>

namespace cm::gamedata
{

namespace msg = link::msg;

namespace
{

constexpr std::uint32_t area_city_zone = 0x8;
constexpr std::uint32_t area_capital = 0x100;
constexpr std::uint32_t area_city = 0x200;
constexpr std::string_view mark = "%s"; // where the name of the zone goes

struct ChatChannels
{
    std::uint32_t id = 0;
    std::uint32_t flags = 0;
    std::string_view pattern{};
    std::string_view short_name{};

    static constexpr auto table()
    {
        return describe("dbc_chat_channels", column<&ChatChannels::flags>("Flags"), column<&ChatChannels::pattern>("Name_lang"),
            column<&ChatChannels::short_name>("Shortcut_lang"));
    }
};

struct AreaTable
{
    std::uint32_t id = 0;
    std::uint32_t parent = 0;
    std::uint32_t flags = 0;
    std::string_view name{};

    static constexpr auto table()
    {
        return describe("dbc_area_table", column<&AreaTable::parent>("ParentAreaID"), column<&AreaTable::flags>("Flags"),
            column<&AreaTable::name>("AreaName_lang"));
    }
};

} // namespace

cm::expected<GameChannels, std::string> GameChannels::read(std::filesystem::path const& client_data, link::Expansion version)
{
    std::vector<Channel> channels;
    std::vector<Area> areas;
    std::vector<Language> languages;
    std::vector<std::string> locales{"enUS"};
    for (std::size_t i = 0; i < locales.size(); ++i)
    {
        auto client = ClientData::open(client_data, version, locales[i]);
        if (!client)
            return cm::unexpected(client.error());
        if (i == 0)
            locales.assign(client->languages().begin(), client->languages().end());
        auto const its_channels = client->read<ChatChannels>();
        auto const its_areas = client->read<AreaTable>();
        if (!its_channels || !its_areas)
            return cm::unexpected(its_channels ? its_areas.error() : its_channels.error());
        auto& language = languages.emplace_back();
        language.locale = locales[i];
        for (auto const& row : its_channels->rows())
        {
            if (i == 0)
                channels.push_back({row.id, row.flags});
            language.patterns.emplace(row.id, row.pattern);
            language.shorts.emplace(row.id, row.short_name);
        }
        for (auto const& row : its_areas->rows())
        {
            if (i == 0)
                areas.push_back({row.id, row.flags, row.parent == 0});
            language.areas.emplace(row.id, row.name);
        }
    }
    return of(version, channels, areas, std::move(languages));
}

cm::expected<GameChannels, std::string> GameChannels::of(
    link::Expansion version, std::vector<Channel> const& channels, std::vector<Area> const& areas, std::vector<Language> languages)
{
    GameChannels out;
    auto& message = out.m_message;
    message.expansion = version;
    std::string locales;
    for (auto& language : languages)
    {
        locales += (locales.empty() ? "" : ", ") + language.locale;
        for (auto* const names : {&language.patterns, &language.shorts, &language.areas})
            for (auto& [id, name] : *names)
                name = link::sanitize_text(name, msg::max_game_channel_name);
    }
    message.source = link::sanitize_text(std::format("{}, {}", link::to_string(version), locales), msg::max_game_data_source);
    for (auto const& channel : channels)
    {
        if (channel.number == 0 || std::ranges::contains(message.channels, channel.number, &msg::GameChannelRule::number))
            return cm::unexpected(std::format("the channel {} of the game comes twice, or is none", channel.number));
        msg::GameChannelRule rule{.number = channel.number, .flags = channel.flags, .names = {}};
        for (auto const names : {&Language::patterns, &Language::shorts})
            for (auto const& language : languages)
                if (auto const its = (language.*names).find(channel.number);
                    its != (language.*names).end() && !its->second.empty() && !std::ranges::contains(rule.names, its->second))
                    rule.names.push_back(its->second);
        if (rule.names.size() > msg::max_game_channel_names)
            rule.names.resize(msg::max_game_channel_names);
        message.channels.push_back(std::move(rule));
    }
    for (auto const& area : areas)
    {
        if (!area.zone || area.id == 0)
            continue; // a part of a city has its flags, and nobody is told to be there
        if ((area.flags & area_city) != 0)
            message.city = area.id;
        if ((area.flags & area_capital) != 0)
            message.capitals.push_back(area.id);
        if ((area.flags & area_city_zone) != 0)
            message.city_zones.push_back(area.id);
    }
    if (message.channels.size() > msg::max_game_channels || message.capitals.size() > msg::max_game_capitals ||
        message.city_zones.size() > msg::max_game_city_zones)
        return cm::unexpected("there are too many channels or cities in the data of the client");
    std::ranges::sort(message.capitals);
    std::ranges::sort(message.city_zones);
    for (auto const& language : languages)
    {
        auto& zones = out.m_zones.emplace_back();
        for (auto const& area : areas)
            if (auto const name = language.areas.find(area.id); area.zone && name != language.areas.end() && !name->second.empty())
            {
                auto& at = zones[name->second]; // several have the same name: the first
                at = at == 0 ? area.id : std::min(at, area.id);
            }
    }
    out.m_languages = std::move(languages);
    return out;
}

std::optional<std::uint32_t> GameChannels::flags(std::uint32_t number) const
{
    auto const at = std::ranges::find(m_message.channels, number, &msg::GameChannelRule::number);
    return at == m_message.channels.end() ? std::nullopt : std::optional{at->flags};
}

std::optional<GameChannels::Found> GameChannels::find(std::string_view name) const
{
    for (std::size_t i = 0; i < m_languages.size(); ++i)
        for (auto const& [number, pattern] : m_languages[i].patterns)
        {
            if (pattern.empty())
                continue;
            auto const at = pattern.find(mark);
            if (at == std::string::npos)
            {
                if (name == pattern)
                    return Found{number, 0, i};
                continue;
            }
            auto const before = std::string_view{pattern}.substr(0, at);
            auto const after = std::string_view{pattern}.substr(at + mark.size());
            if (name.size() <= before.size() + after.size() || !name.starts_with(before) || !name.ends_with(after))
                continue;
            auto const zone = m_zones[i].find(name.substr(before.size(), name.size() - before.size() - after.size()));
            return Found{number, zone == m_zones[i].end() ? 0 : zone->second, i};
        }
    return std::nullopt;
}

std::optional<std::string> GameChannels::name(std::uint32_t number, std::uint32_t zone, std::size_t language) const
{
    if (language >= m_languages.size())
        return std::nullopt;
    auto const& its = m_languages[language];
    auto const pattern = its.patterns.find(number);
    if (pattern == its.patterns.end() || pattern->second.empty())
        return std::nullopt;
    auto name = pattern->second;
    auto const at = name.find(mark);
    if (at == std::string::npos)
        return name;
    auto const area = its.areas.find(zone);
    if (area == its.areas.end() || area->second.empty())
        return std::nullopt;
    return name.replace(at, mark.size(), area->second);
}

} // namespace cm::gamedata
