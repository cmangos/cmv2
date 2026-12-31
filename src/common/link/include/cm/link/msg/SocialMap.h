// SPDX-License-Identifier: MIT
// Family 0x21xx: maps → the social service, presence and game facts; and back, what the others see of a player that its map does not
// decide: its guild (PlayerGuild), its group (PlayerGroup).
//
//   SocialGameData                state: the channels of the game and the cities, at every connection, before
//                                 SocialHello (protocol 9); the social service takes the first map's of each realm
//   SocialHello → SocialWelcome   resync: every player the map holds, at every connection
//   PlayerEntered, PlayerLeft     state: a player enters or leaves the map's world
//   PlayerFacts                   state: the player's game facts changed (sent whole: the latest wins)
//
// One map process may have the worlds of several realms: each message says which it is about (`realm`), and SocialHello is for one
// realm, its players only.
// Every presence message carries the character's lease epoch: the social service keeps the
// highest per character and ignores what is older. A `transfer_out` leaves the player "in transit": shown offline only
// if no newer `PlayerEntered` comes within 10 s. The group stats, announcements and battles (0x22xx, 0x23xx) come with
// their code.
#pragma once

#include <cm/link/Expansion.h>
#include <cm/link/Limits.h>
#include <cm/link/Message.h>
#include <cm/link/Messages.h>
#include <cm/link/msg/Realm.h> // Faction
#include <cm/link/msg/Social.h>
#include <cm/link/msg/SocialGroup.h> // subgroup_count

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace cm::link
{

namespace msg
{

inline constexpr std::size_t max_map_players = 0xFFFF; // players of one map process (SocialHello)
inline constexpr std::size_t max_languages = 64;       // languages a character speaks
inline constexpr std::size_t max_away_message = max_chat_text;
inline constexpr std::size_t max_game_data_source = 128;   // SocialGameData.source, bytes
inline constexpr std::size_t max_game_channels = 64;       // channels of the game (ChatChannels: 13 in 3.3.5a)
inline constexpr std::size_t max_game_channel_names = 64;  // one channel's patterns and short names, every locale
inline constexpr std::size_t max_game_channel_name = 128;  // one of them, bytes
inline constexpr std::size_t max_game_capitals = 256;      // capitals: their city channels are the one "City" channel
inline constexpr std::size_t max_game_city_zones = 4'096;  // zones where the city channels are offered

// The kind of map a player is on (the game data's map types).
enum class MapType : std::uint8_t
{
    continent,
    dungeon,
    raid,
    battleground,
    arena,
};

// A player's game facts: a closed list, all numbers of the game data. Durable facts
// (guild, rank, group, teams, friends) come from the store; account facts (security, mute) from the login service.
struct GameFacts
{
    std::string name;
    std::uint8_t race = 0;
    std::uint8_t class_id = 0;
    std::uint8_t gender = 0;
    Faction faction = Faction::alliance;
    std::uint32_t map = 0;
    MapType map_type = MapType::continent;
    std::uint32_t instance = 0;
    std::uint32_t zone = 0;
    std::uint8_t level = 1;
    bool afk = false;
    bool dnd = false;
    std::string away_message; // the AFK or DND message
    bool dead = false;
    bool ghost = false;
    bool pvp = false;
    bool ffa_pvp = false;
    bool gm_on = false;            // game master mode
    bool gm_visible = true;
    bool gm_badge = false;         // the badge on its chat
    bool accepts_whispers = true;  // a game master who refuses whispers is "not found" to players
    std::vector<std::uint32_t> languages; // the languages it speaks (skills and auras), universal (0) aside
    bool language_forced = false;  // an aura makes it speak `forced_language`
    std::uint32_t forced_language = 0;
    std::uint32_t deserter_ms = 0; // the deserter debuff's time left (0: none; a duration)
    bool low_level_raids = false;  // 3.3.5a: it lets itself be invited to a raid, although it is below their level

    static void fields(auto& self, auto& io)
    {
        io.string(self.name, limits::name);
        io.u8(self.race);
        io.u8(self.class_id);
        io.u8(self.gender);
        io.enumeration(self.faction, Faction::horde);
        io.u32(self.map);
        io.enumeration(self.map_type, MapType::arena);
        io.u32(self.instance);
        io.u32(self.zone);
        io.u8(self.level, 1, 255);
        io.boolean(self.afk);
        io.boolean(self.dnd);
        io.string(self.away_message, max_away_message);
        io.boolean(self.dead);
        io.boolean(self.ghost);
        io.boolean(self.pvp);
        io.boolean(self.ffa_pvp);
        io.boolean(self.gm_on);
        io.boolean(self.gm_visible);
        io.boolean(self.gm_badge);
        io.boolean(self.accepts_whispers);
        io.list(self.languages, max_languages);
        io.boolean(self.language_forced);
        io.u32(self.forced_language);
        io.u32(self.deserter_ms);
        io.boolean(self.low_level_raids);
    }
    friend bool operator==(GameFacts const&, GameFacts const&) = default;
};

// Where a player's client is: its relay and the session there (the delivery point).
struct Route
{
    std::uint64_t relay = 0; // the relay's process id
    std::uint64_t session = 0;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.relay);
        io.u64(self.session);
    }
    friend bool operator==(Route const&, Route const&) = default;
};

// A player a map holds.
struct PlayerPresence
{
    std::uint32_t character = limits::min_character;
    std::uint32_t account = 0;
    Route route;
    std::uint64_t epoch = 0; // its lease epoch on this map
    GameFacts facts;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.character, limits::min_character, limits::max_character);
        io.u32(self.account);
        io.object(self.route);
        io.u64(self.epoch);
        io.object(self.facts);
    }
    friend bool operator==(PlayerPresence const&, PlayerPresence const&) = default;
};

struct SocialWelcome
{
    std::uint32_t players = 0; // the players taken (those of an older epoch than known are not)

    static void fields(auto& self, auto& io) { io.u32(self.players); }
    friend bool operator==(SocialWelcome const&, SocialWelcome const&) = default;
};

// Map → the social service (resync): at every connection, every player the map holds. A player the social service knew on this map and
// that is not listed is put in transit (it left during the cut, or moved to another map).
struct SocialHello
{
    static constexpr Opcode opcode{0x2101};
    static constexpr MessageClass message_class = MessageClass::resync;
    using Reply = SocialWelcome;

    std::uint8_t realm = 1;
    std::vector<PlayerPresence> players;

    static void fields(auto& self, auto& io)
    {
        io.u8(self.realm, limits::min_realm_id, limits::max_realm_id);
        io.list(self.players, max_map_players);
    }
    friend bool operator==(SocialHello const&, SocialHello const&) = default;
};

enum class EnterReason : std::uint8_t
{
    login,
    transfer_in, // handed over from another map
};

// Map → the social service (state): a player enters the map's world.
struct PlayerEntered
{
    static constexpr Opcode opcode{0x2102};
    static constexpr MessageClass message_class = MessageClass::state;

    std::uint8_t realm = 1;
    PlayerPresence player;
    EnterReason reason = EnterReason::login;

    static void fields(auto& self, auto& io)
    {
        io.u8(self.realm, limits::min_realm_id, limits::max_realm_id);
        io.object(self.player);
        io.enumeration(self.reason, EnterReason::transfer_in);
    }
    friend bool operator==(PlayerEntered const&, PlayerEntered const&) = default;
};

enum class LeaveReason : std::uint8_t
{
    logout,       // its player left the game, and was told so
    transfer_out, // handed over to another map: in transit, never shown offline for it
    kicked,
    linkdead, // its client's connection is gone, or it was called elsewhere
};

// Map → the social service (state): a player leaves the map's world.
struct PlayerLeft
{
    static constexpr Opcode opcode{0x2103};
    static constexpr MessageClass message_class = MessageClass::state;

    std::uint8_t realm = 1;
    std::uint32_t character = limits::min_character;
    std::uint64_t epoch = 0;
    LeaveReason reason = LeaveReason::logout;

    static void fields(auto& self, auto& io)
    {
        io.u8(self.realm, limits::min_realm_id, limits::max_realm_id);
        io.u32(self.character, limits::min_character, limits::max_character);
        io.u64(self.epoch);
        io.enumeration(self.reason, LeaveReason::linkdead);
    }
    friend bool operator==(PlayerLeft const&, PlayerLeft const&) = default;
};

// Map → the social service (state): the player's facts changed. The whole record: the latest wins (a few hundred bytes).
struct PlayerFacts
{
    static constexpr Opcode opcode{0x2104};
    static constexpr MessageClass message_class = MessageClass::state;

    std::uint8_t realm = 1;
    std::uint32_t character = limits::min_character;
    std::uint64_t epoch = 0;
    GameFacts facts;

    static void fields(auto& self, auto& io)
    {
        io.u8(self.realm, limits::min_realm_id, limits::max_realm_id);
        io.u32(self.character, limits::min_character, limits::max_character);
        io.u64(self.epoch);
        io.object(self.facts);
    }
    friend bool operator==(PlayerFacts const&, PlayerFacts const&) = default;
};

// A channel of the game as the game data gives it (ChatChannels): its number, its flags, its names.
struct GameChannelRule
{
    std::uint32_t number = 1;      // 1 and above: 0 names a custom channel on the link (ChannelRef)
    std::uint32_t flags = 0;       // ChatChannels' flags, the same bits in the three versions
    std::vector<std::string> names; // its patterns ("General - %s") then its short names ("General"), every locale

    static void fields(auto& self, auto& io)
    {
        io.u32(self.number, 1, 0xFFFFFFFFU);
        io.u32(self.flags);
        io.strings(self.names, max_game_channel_names, max_game_channel_name);
    }
    friend bool operator==(GameChannelRule const&, GameChannelRule const&) = default;
};

// Map → the social service (state, protocol 9): what the social service needs of the game data for the channels of the game, read by the
// map from its client's data (ChatChannels, AreaTable: the centre reads no file of the client).
// Sent at every connection, before SocialHello, and again when the map read other data: the last one counts. Kept while the map
// is away. Without the client's data: no channel, and the version of the game all the same.
struct SocialGameData
{
    static constexpr Opcode opcode{0x2105};
    static constexpr MessageClass message_class = MessageClass::state;

    std::uint8_t realm = 1;
    Expansion expansion = Expansion::classic;
    std::string source;     // what the data was taken from, for people ("2.4.3.8606 enUS")
    std::uint32_t city = 0; // the area named "City": Trade's zone in every capital (0: none)
    std::vector<GameChannelRule> channels;
    std::vector<std::uint32_t> capitals;   // zones whose city channels are the one "City" channel
    std::vector<std::uint32_t> city_zones; // zones where the city channels are offered (Trade, GuildRecruitment)

    static void fields(auto& self, auto& io)
    {
        io.u8(self.realm, limits::min_realm_id, limits::max_realm_id);
        io.enumeration(self.expansion, Expansion::wotlk);
        io.string(self.source, max_game_data_source);
        io.u32(self.city);
        io.list(self.channels, max_game_channels);
        io.list(self.capitals, max_game_capitals);
        io.list(self.city_zones, max_game_city_zones);
    }
    friend bool operator==(SocialGameData const&, SocialGameData const&) = default;
};

// The social service → map (state): the guild of a player it has in its world, and its rank there. Said of each who comes, of all of them
// when the map comes back, and at each change.
struct PlayerGuild
{
    static constexpr Opcode opcode{0x2106};
    static constexpr MessageClass message_class = MessageClass::state;

    std::uint8_t realm = 1;
    std::uint32_t character = limits::min_character;
    std::uint32_t guild = 0; // 0: none
    std::uint8_t rank = 0;

    static void fields(auto& self, auto& io)
    {
        io.u8(self.realm, limits::min_realm_id, limits::max_realm_id);
        io.u32(self.character, limits::min_character, limits::max_character);
        io.u32(self.guild);
        io.u8(self.rank);
    }
    friend bool operator==(PlayerGuild const&, PlayerGuild const&) = default;
};

// The social service → map (state): the group of a player it has in its world, a raid as a whole, its subgroup there, and whether it leads it. Those of
// one group see each other's ghosts; some spells are for a subgroup, others for a whole raid. Said when it changes, and again of those who have one when the map comes back; until then, who comes in has none.
struct PlayerGroup
{
    static constexpr Opcode opcode{0x2107};
    static constexpr MessageClass message_class = MessageClass::state;

    std::uint8_t realm = 1;
    std::uint32_t character = limits::min_character;
    std::uint32_t group = 0; // 0: none
    std::uint8_t subgroup = 0; // of a raid, from 0; a party is one
    bool leads = false;

    static void fields(auto& self, auto& io)
    {
        io.u8(self.realm, limits::min_realm_id, limits::max_realm_id);
        io.u32(self.character, limits::min_character, limits::max_character);
        io.u32(self.group);
        io.u8(self.subgroup, 0, subgroup_count - 1);
        io.boolean(self.leads);
    }
    friend bool operator==(PlayerGroup const&, PlayerGroup const&) = default;
};

// The family, for Registry.h.
using SocialMapFamily = TypeList<GameFacts, Route, PlayerPresence, SocialWelcome, SocialHello, PlayerEntered,
                                 PlayerLeft, PlayerFacts, GameChannelRule, SocialGameData, PlayerGuild, PlayerGroup>;

} // namespace msg

[[nodiscard]] constexpr std::string_view to_string(msg::LeaveReason reason) noexcept
{
    switch (reason)
    {
    case msg::LeaveReason::logout: return "logout";
    case msg::LeaveReason::transfer_out: return "transfer_out";
    case msg::LeaveReason::kicked: return "kicked";
    case msg::LeaveReason::linkdead: return "linkdead";
    }
    return "?";
}

} // namespace cm::link
