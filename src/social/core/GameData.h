// SPDX-License-Identifier: MIT
// The channels of the game of a realm, and which zones are cities. They come from its map, which reads them in the client's data
// (SocialGameData).
//
// The rules come from the channel's flags, the same bits in the three versions:
//   0x2      one channel for each zone ("General - %s"); without it, one for the realm
//   0x10     only in the zones of a city (Trade, GuildRecruitment, 3.3.5a's LookingForGroup); its place waits elsewhere
//   0x20     in a capital, named after the "City" area: one Trade for every capital
//   0x40000  LookingForGroup. Without 0x10, as in 2.4.3: for those who look for a group only
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/link/Expansion.h>
#include <cm/link/msg/SocialMap.h>

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace cm::social
{

struct GameChannel
{
    std::uint32_t number = 0;
    std::uint32_t flags = 0;
    std::vector<std::string> names; // every locale's pattern and short name

    [[nodiscard]] bool zone_dependent() const noexcept { return (flags & 0x2U) != 0; }
    [[nodiscard]] bool city_only() const noexcept { return (flags & 0x10U) != 0; }
    [[nodiscard]] bool city_named() const noexcept { return zone_dependent() && (flags & 0x20U) != 0; }
    [[nodiscard]] bool looking_for_group() const noexcept { return (flags & 0x40000U) != 0 && !city_only(); }
};

class GameData
{
public:
    // From a map's message: refused (and why) when a channel comes twice. Zones 0 are left out.
    [[nodiscard]] static cm::expected<GameData, std::string> from(link::msg::SocialGameData const& message);

    [[nodiscard]] link::Expansion expansion() const noexcept { return m_expansion; }
    [[nodiscard]] std::string const& source() const noexcept { return m_source; }
    [[nodiscard]] GameChannel const* channel(std::uint32_t number) const;
    [[nodiscard]] std::map<std::uint32_t, GameChannel> const& channels() const noexcept { return m_channels; }
    [[nodiscard]] bool capital(std::uint32_t zone) const { return m_capitals.contains(zone); }
    [[nodiscard]] bool city_zone(std::uint32_t zone) const { return m_city_zones.contains(zone); }
    [[nodiscard]] std::uint32_t city_area() const noexcept { return m_city; }
    // A name a custom channel may not take: one of a channel of the game, in any locale (its key, name_key()).
    [[nodiscard]] bool reserved(std::string const& key) const { return m_reserved.contains(key); }

private:
    link::Expansion m_expansion = link::Expansion::classic;
    std::string m_source;
    std::uint32_t m_city = 0;
    std::map<std::uint32_t, GameChannel> m_channels;
    std::set<std::uint32_t> m_capitals;
    std::set<std::uint32_t> m_city_zones;
    std::set<std::string> m_reserved;
};

} // namespace cm::social
