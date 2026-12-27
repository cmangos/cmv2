// SPDX-License-Identifier: MIT
// Family 0x0Bxx (the login service's): realms, placement, map leases, routes, instances. For now
// only RealmSettings, which the login service pushes to the store (creation and naming rules) and the social service (the factions'
// rules); the rest of the family comes with the login service's link to the game side (L6-L10).
#pragma once

#include <cm/link/Limits.h>
#include <cm/link/Message.h>
#include <cm/link/Messages.h> // Expansion
#include <cm/link/msg/StoreData.h> // min_realm, max_realm

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cm::link
{

// A realm's kind of play. Neutral: the relay shows it in its client's own terms.
enum class RealmKind : std::uint8_t
{
    normal,
    pvp,
    rp,
    rp_pvp,
};

// A realm's game content (one per realm), and the expansion an account may play: Expansion
// (Messages.h: classic, tbc, wotlk).

// The two factions of the playable races.
enum class Faction : std::uint8_t
{
    alliance,
    horde,
};

namespace msg
{

// Flags of a realm (RealmSettings::flags).
namespace realm_flags
{
// On a PvP realm, an account may have characters of both factions (cmangos's AllowTwoSide.Accounts). Off by default:
// one faction per account on a PvP realm.
inline constexpr std::uint32_t two_sided_accounts = 1U << 0;
// In a party (not a raid), every member may send a raid warning. Off: raid warnings only in a raid. In a raid, only its
// leader and assistants may, in every version. The versions differ (the wiki and the three cmangos cores agree):
// 2.4.3 lets a party's members warn, 1.12.1 and 3.3.5a do not; party_raid_warnings_by_default() gives that rule.
inline constexpr std::uint32_t party_raid_warnings = 1U << 1;
} // namespace realm_flags

// The raid warnings of a party, by the realm's game version (realm_flags::party_raid_warnings): allowed in 2.4.3 only.
[[nodiscard]] constexpr bool party_raid_warnings_by_default(Expansion expansion) noexcept
{
    return expansion == Expansion::tbc;
}

// What players of the two factions may do together on a realm (RealmSettings::cross_faction): cmangos's
// AllowTwoSide.Interaction.*, AllowTwoSide.WhoList and AllowTwoSide.AddFriend, all off by default. One list for the
// three versions (a version without the feature ignores its bit: trade is 1.12.1's only setting in cmangos, the
// calendar 3.3.5a's). They bind players only: game masters (security > 0) may always.
namespace cross_faction
{
inline constexpr std::uint16_t chat = 1U << 0;     // whispers; say, yell and emotes understood (Interaction.Chat)
inline constexpr std::uint16_t channel = 1U << 1;  // one set of channels for both factions (Interaction.Channel)
inline constexpr std::uint16_t group = 1U << 2;    // groups and raids, and their chat (Interaction.Group)
inline constexpr std::uint16_t guild = 1U << 3;    // guilds, charters, arena teams, and their chat (Interaction.Guild)
inline constexpr std::uint16_t auction = 1U << 4;  // one auction house for both factions (Interaction.Auction)
inline constexpr std::uint16_t mail = 1U << 5;     // mail (Interaction.Mail)
inline constexpr std::uint16_t who = 1U << 6;      // /who lists both factions (WhoList)
inline constexpr std::uint16_t friends = 1U << 7;  // a friend of the other faction (AddFriend)
inline constexpr std::uint16_t trade = 1U << 8;    // trade (Interaction.Trade)
inline constexpr std::uint16_t calendar = 1U << 9; // calendar invitations (Interaction.Calendar)
inline constexpr std::uint16_t all = (1U << 10) - 1;
inline constexpr std::size_t count = 10;
} // namespace cross_faction

// Alphabets a character name may be written in (NamingRules::alphabets). A name is written in **one** of the allowed
// alphabets, never mixed.
namespace alphabet
{
inline constexpr std::uint8_t basic_latin = 1U << 0;    // a-z, A-Z
inline constexpr std::uint8_t extended_latin = 1U << 1; // basic Latin, Latin-1 letters, Latin Extended-A
inline constexpr std::uint8_t cyrillic = 1U << 2;       // А-я, Ё, ё
inline constexpr std::uint8_t east_asian = 1U << 3;     // Hangul, kana, CJK ideographs, half-width forms
inline constexpr std::uint8_t all = basic_latin | extended_latin | cyrillic | east_asian;
// cmangos's default (StrictPlayerNames = 0): extended Latin, Cyrillic or East Asian.
inline constexpr std::uint8_t normal = extended_latin | cyrillic | east_asian;
} // namespace alphabet

inline constexpr std::uint8_t max_name_characters = 12; // what the clients accept

// How a character name is checked on a realm. The name is first normalised (first letter
// upper case, the others lower case), then its length is counted in characters.
struct NamingRules
{
    std::uint8_t min_length = 2;                      // 1 to 12 characters
    std::uint8_t max_length = max_name_characters;    // min_length to 12
    std::uint8_t alphabets = alphabet::normal;        // alphabet bits, at least one

    static void fields(auto& self, auto& io)
    {
        io.u8(self.min_length, 1, max_name_characters);
        io.u8(self.max_length, self.min_length, max_name_characters); // min_length is read first: max ≥ min
        io.u8(self.alphabets, 1, alphabet::all);
    }
    friend bool operator==(NamingRules const&, NamingRules const&) = default;
};

// Who may create which character on a realm (the user decision of 2026-12-16, character creation). Game masters (security > 0) are not bound by the
// closed races, classes and factions, nor by the one-faction rule, nor by reserved names (as in cmangos).
struct CreationRules
{
    std::uint8_t per_realm = 10;   // characters of one account on this realm (the clients show 10)
    std::uint16_t per_account = 50; // characters of one account on every realm of the install
    std::uint8_t closed_factions = 0; // bit 0: Alliance, bit 1: Horde: creation closed for players
    std::uint64_t closed_races = 0;   // bit n: race n closed for players
    std::uint64_t closed_classes = 0; // bit n: class n closed for players

    static void fields(auto& self, auto& io)
    {
        io.u8(self.per_realm);
        io.u16(self.per_account);
        io.u8(self.closed_factions, 3);
        io.u64(self.closed_races);
        io.u64(self.closed_classes);
    }
    friend bool operator==(CreationRules const&, CreationRules const&) = default;
};

// A game setting of a realm, given to its maps as it is (the login service keeps them; the centre reads none, but the social service's
// two limits of the friends lists, msg/SocialPeople.h).
struct GameSetting
{
    std::string key;
    std::string value;

    static void fields(auto& self, auto& io)
    {
        io.string(self.key, limits::setting_key);
        io.string(self.value, limits::setting_value);
    }
    friend bool operator==(GameSetting const&, GameSetting const&) = default;
};

// The value of the game setting `key` among `settings`, its key compared without case (mangosd.conf's keys, whose case
// does not matter: the login service stores them in lower case); the last one given wins; none: absent. What every reader of
// the game settings uses (the maps, the relays).
[[nodiscard]] inline std::optional<std::string_view> find_game_setting(std::span<const GameSetting> settings,
                                                                      std::string_view key) noexcept
{
    auto const lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };
    for (auto it = settings.rbegin(); it != settings.rend(); ++it)
        if (std::ranges::equal(it->key, key, [&](char a, char b) { return lower(a) == lower(b); }))
            return std::string_view{it->value};
    return std::nullopt;
}

inline constexpr std::size_t max_client_families = 8;

// the login service → maps, relays, the store, the social service (state): one realm's settings, sent in full at every connection and
// at every change; the highest `version` wins. The store serves every realm: it receives one per realm.
struct RealmSettings
{
    static constexpr Opcode opcode{0x0B08};
    static constexpr MessageClass message_class = MessageClass::state;

    std::uint8_t realm = 1; // 1 to 255
    std::string name;
    RealmKind type = RealmKind::normal;
    Expansion expansion = Expansion::tbc;
    std::vector<std::string> client_families; // e.g. "tbc-2.4.3"
    std::uint32_t flags = 0;                  // realm_flags
    std::uint16_t cross_faction = 0;          // cross_faction bits: what the two factions' players may do together
    std::uint8_t time_zone = 1;               // the realm list's category (a number of the game data)
    NamingRules naming;
    CreationRules creation;
    std::vector<GameSetting> game;
    std::uint64_t version = 0;

    static void fields(auto& self, auto& io)
    {
        io.u8(self.realm, min_realm, max_realm);
        io.string(self.name, limits::name);
        io.enumeration(self.type, RealmKind::rp_pvp);
        io.enumeration(self.expansion, Expansion::wotlk);
        io.strings(self.client_families, max_client_families, limits::name);
        io.u32(self.flags);
        io.u16(self.cross_faction, 0, cross_faction::all);
        io.u8(self.time_zone);
        io.object(self.naming);
        io.object(self.creation);
        io.list(self.game, limits::settings);
        io.u64(self.version);
    }
    friend bool operator==(RealmSettings const&, RealmSettings const&) = default;
};

// The family, for Registry.h.
using RealmFamily = TypeList<NamingRules, CreationRules, GameSetting, RealmSettings>;

} // namespace msg

[[nodiscard]] constexpr std::string_view to_string(RealmKind type) noexcept
{
    switch (type)
    {
    case RealmKind::normal:
        return "normal";
    case RealmKind::pvp:
        return "pvp";
    case RealmKind::rp:
        return "rp";
    case RealmKind::rp_pvp:
        return "rp_pvp";
    }
    return "?";
}

// The name of a cross_faction bit (its index, 0 to cross_faction::count - 1), as statuses and the administration
// show it.
[[nodiscard]] constexpr std::string_view cross_faction_name(std::size_t index) noexcept
{
    constexpr std::array<std::string_view, msg::cross_faction::count> names{
        "chat", "channel", "group", "guild", "auction", "mail", "who", "friends", "trade", "calendar"};
    return index < names.size() ? names[index] : std::string_view{"?"};
}

// (Not to_string: the node has its own for this enumeration, and ADL would find both.)
[[nodiscard]] constexpr std::string_view expansion_name(Expansion expansion) noexcept
{
    switch (expansion)
    {
    case Expansion::classic:
        return "classic";
    case Expansion::tbc:
        return "tbc";
    case Expansion::wotlk:
        return "wotlk";
    }
    return "?";
}

} // namespace cm::link
