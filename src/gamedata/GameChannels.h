// SPDX-License-Identifier: MIT
// The channels of the game (General, Trade, LocalDefense...) of one version, as the client's data give them. A map tells the social
// service of them, which reads no such data (message()); the relay names them to its clients, each in its language: a client names a
// channel when it joins it, and the server when it moves the player to another zone.
//
// The cities, among the zones: 0x100 a capital, 0x8 where Trade is, 0x200 the area named "City", whose name the Trade of every capital
// takes.
#pragma once

#include <cm/bytes/Expected.h>
#include <cm/link/Expansion.h>
#include <cm/link/msg/SocialMap.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cm::gamedata
{

// Of a channel's flags, the same in the three versions.
namespace game_channel_flag
{
inline constexpr std::uint32_t trade = 0x8;
inline constexpr std::uint32_t capitals = 0x20;   // one for all of them, under "City"
inline constexpr std::uint32_t looking = 0x40000; // for who looks for a group
} // namespace game_channel_flag

class GameChannels
{
public:
    struct Channel
    {
        std::uint32_t number = 0;
        std::uint32_t flags = 0;
    };
    struct Area
    {
        std::uint32_t id = 0;
        std::uint32_t flags = 0;
        bool zone = true; // else a part of one
    };
    struct Language
    {
        std::string locale;
        std::map<std::uint32_t, std::string> patterns; // "General - %s"
        std::map<std::uint32_t, std::string> shorts;   // "General"
        std::map<std::uint32_t, std::string> areas;
    };

    // In all the languages there are. Slow.
    [[nodiscard]] static cm::expected<GameChannels, std::string> read(std::filesystem::path const& client_data, link::Expansion version);
    [[nodiscard]] static cm::expected<GameChannels, std::string> of(
        link::Expansion version, std::vector<Channel> const& channels, std::vector<Area> const& areas, std::vector<Language> languages);

    [[nodiscard]] link::msg::SocialGameData const& message() const noexcept { return m_message; } // but its realm
    [[nodiscard]] std::optional<std::uint32_t> flags(std::uint32_t number) const;

    // What a client's full name of a channel stands for: "General - Elwynn Forest". The zone 0: none, or not known.
    struct Found
    {
        std::uint32_t number = 0;
        std::uint32_t zone = 0;
        std::size_t language = 0;
    };
    [[nodiscard]] std::optional<Found> find(std::string_view name) const;
    // Its name in that zone. Nothing: the data have not this number, or not this area.
    [[nodiscard]] std::optional<std::string> name(std::uint32_t number, std::uint32_t zone, std::size_t language) const;

private:
    link::msg::SocialGameData m_message;
    std::vector<Language> m_languages;
    std::vector<std::map<std::string, std::uint32_t, std::less<>>> m_zones; // by name, for each language
};

} // namespace cm::gamedata
