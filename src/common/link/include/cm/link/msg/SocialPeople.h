// SPDX-License-Identifier: MIT
// Family 0x20xx (continued) and 0x22xx: the people of a realm, on the social service.
// Neutral both ways: the relay decodes its client's requests into these
// commands and renders the events in its client's terms and its session's language; the social service never reads nor writes a
// client packet.
//
//   relay → the social service   ContactCommand: the friends and ignore list (list, add, remove, note)
//                       WhoQuery: /who with its filters, or a game master's /whois
//   the social service → relay   ContactEvent: the whole list, a friend's status (online, offline), a command's result
//                       WhoResult, WhoisResult; AnnounceEvent: an announcement, by text id and arguments
//   map → the social service     Announce: a notice to a scope of the map's realm (everyone, a faction, a zone, game masters)
//
// The contacts are kept by the store (character_contact; msg/SocialContacts.h): the social service holds the lists of the
// characters in the world, loaded when they come, and applies the ignores to every message it delivers.
#pragma once

#include <cm/link/Limits.h>
#include <cm/link/Message.h>
#include <cm/link/Messages.h>
#include <cm/link/msg/Realm.h> // Faction
#include <cm/link/msg/Social.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace cm::link
{

namespace msg
{

// The limits of a friends list (checked by the social service), by the realm's game version: the clients' own (1.12.1 and 2.4.3:
// 50 friends and 25 ignores; 3.3.5a: 100 and 50; the three cmangos cores agree). A realm's game settings may change them
// (RealmSettings::game, keys `Contacts.MaxFriends` and `Contacts.MaxIgnores`; the social service reads these two).
struct ContactCaps
{
    std::uint16_t friends = 50;
    std::uint16_t ignores = 25;
    friend bool operator==(ContactCaps const&, ContactCaps const&) = default;
};
[[nodiscard]] constexpr ContactCaps contact_caps_by_default(Expansion expansion) noexcept
{
    return expansion == Expansion::wotlk ? ContactCaps{100, 50} : ContactCaps{50, 25};
}
inline constexpr std::string_view max_friends_setting = "Contacts.MaxFriends";
inline constexpr std::string_view max_ignores_setting = "Contacts.MaxIgnores";

// A contact's note, in bytes (the clients let a player type 48 characters).
inline constexpr std::size_t max_contact_note = 256;
// The contacts of one list (friends and ignores together); the realm's limits are the social service's settings, below this.
inline constexpr std::size_t max_contacts = 1024;
// /who: the rows of one answer (the clients show 49; the social service's setting `who.max_rows`), the zones and the free
// strings of one query, and a free string's length.
inline constexpr std::size_t max_who_rows = 255;
inline constexpr std::size_t max_who_zones = 16;
inline constexpr std::size_t max_who_strings = 8;
inline constexpr std::size_t max_who_string = 128;
// The zones that have one word in their name.
inline constexpr std::size_t max_who_word_zones = 1024;
// An announcement's arguments, and each one's length.
inline constexpr std::size_t max_announce_arguments = 16;
inline constexpr std::size_t max_announce_argument = 256;

// ---- Contacts -------------------------------------------------------------------------------------------------------

// What a session asks of its contact list.
enum class ContactVerb : std::uint8_t
{
    list,          // the whole list (ContactEvent `list`)
    add_friend,    // `name`; `note`
    remove_friend, // `guid`, or `name` when 0
    set_note,      // `guid` (or `name`), `note`
    add_ignore,    // `name`
    remove_ignore, // `guid`, or `name` when 0
};

// Relay → the social service (stream): a session's contact request. The outcome comes back as a ContactEvent.
struct ContactCommand
{
    static constexpr Opcode opcode{0x2003};
    static constexpr MessageClass message_class = MessageClass::stream;

    std::uint64_t session = 0;
    std::uint32_t account = 0;
    std::uint32_t character = limits::min_character;
    ContactVerb verb = ContactVerb::list;
    std::uint32_t guid = 0; // a contact by its GUID (0: by `name`)
    std::string name;       // a character's name, as typed
    std::string note;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.session);
        io.u32(self.account);
        io.u32(self.character, limits::min_character, limits::max_character);
        io.enumeration(self.verb, ContactVerb::remove_ignore);
        io.u32(self.guid, 0, limits::max_character);
        io.string(self.name, max_chat_target);
        io.string(self.note, max_contact_note);
    }
    friend bool operator==(ContactCommand const&, ContactCommand const&) = default;
};

// A contact's flags (Contact::flags): neutral bits, the relay renders its client's.
namespace contact_flag
{
inline constexpr std::uint8_t friend_ = 0x01;
inline constexpr std::uint8_t ignored = 0x02;
inline constexpr std::uint8_t all = 0x03;
} // namespace contact_flag

// One contact, as a session sees it: a friend online shows where it is.
struct Contact
{
    std::uint32_t guid = limits::min_character;
    std::string name;
    std::uint8_t flags = 0; // contact_flag bits
    std::string note;
    bool online = false; // a friend in the world (ignores: always false)
    bool afk = false;
    bool dnd = false;
    std::uint32_t zone = 0; // online: its zone
    std::uint8_t level = 0; // online: its level
    std::uint8_t class_id = 0;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.guid, limits::min_character, limits::max_character);
        io.string(self.name, limits::name);
        io.u8(self.flags, 0, contact_flag::all);
        io.string(self.note, max_contact_note);
        io.boolean(self.online);
        io.boolean(self.afk);
        io.boolean(self.dnd);
        io.u32(self.zone);
        io.u8(self.level);
        io.u8(self.class_id);
    }
    friend bool operator==(Contact const&, Contact const&) = default;
};

enum class ContactEventKind : std::uint8_t
{
    list,   // `contacts`: the whole list
    status, // `contacts`: one friend that came online (its place) or went offline
    result, // the outcome of a command: `result`, `name`, and the contact concerned in `contacts` when there is one
    moved,  // `contacts`: one friend online, in another zone (3.3.5a)
    away,   // `contacts`: one friend online, away, busy, or neither any more (3.3.5a)
};

// The outcome of a contact command (the game's friend results, in the contract's terms).
enum class ContactResult : std::uint8_t
{
    friend_added,      // `contacts`: the friend, online or not
    friend_removed,
    note_set,
    ignore_added,
    ignore_removed,
    not_found,         // `name`: no such character on this realm
    self,              // a player cannot add itself
    already_friend,
    already_ignored,
    not_friend,
    not_ignored,
    friends_full,      // the realm's limit of friends
    ignores_full,
    wrong_faction,     // a friend of the other faction, on a realm that keeps them apart
    ignoring_you,      // a whisper to a player who ignores the sender: `name` is that player
    unavailable,       // the store cannot be reached, or the list is not loaded yet: try again
};

// the social service → relay (stream): a contact event for `sessions` (one session: the list's holder).
struct ContactEvent
{
    static constexpr Opcode opcode{0x2084};
    static constexpr MessageClass message_class = MessageClass::stream;

    std::vector<std::uint64_t> sessions;
    ContactEventKind kind = ContactEventKind::list;
    ContactResult result = ContactResult::friend_added;
    std::string name;
    std::vector<Contact> contacts;

    static void fields(auto& self, auto& io)
    {
        io.list(self.sessions, max_recipients);
        io.enumeration(self.kind, ContactEventKind::away);
        io.enumeration(self.result, ContactResult::unavailable);
        io.string(self.name, max_chat_target);
        io.list(self.contacts, max_contacts);
    }
    friend bool operator==(ContactEvent const&, ContactEvent const&) = default;
};

// ---- /who and /whois --------------------------------------------------------------------------------------------------

// A free word of a /who: a part of the name of the player, of its guild, or of the zone where it is. The names of the zones are its
// client's, in its language: the relay finds them.
struct WhoWord
{
    std::string text;
    std::vector<std::uint32_t> zones; // whose name has it

    static void fields(auto& self, auto& io)
    {
        io.string(self.text, max_who_string);
        io.list(self.zones, max_who_word_zones);
    }
    friend bool operator==(WhoWord const&, WhoWord const&) = default;
};

// Relay → the social service (stream): /who with its filters (every one optional), or a game master's /whois of `name`.
struct WhoQuery
{
    static constexpr Opcode opcode{0x2004};
    static constexpr MessageClass message_class = MessageClass::stream;

    std::uint64_t session = 0;
    std::uint32_t account = 0;
    std::uint32_t character = limits::min_character;
    bool whois = false;            // a game master's /whois of `name` (exact, whatever its case)
    std::uint8_t level_min = 0;    // 0: no bound
    std::uint8_t level_max = 0;    // 0: no bound
    std::string name;              // a part of the name, whatever its case (empty: any)
    std::string guild;             // a part of the guild's name (empty: any)
    std::uint32_t races = 0;       // bit n: race n of the game data (0: any)
    std::uint32_t classes = 0;     // bit n: class n (0: any)
    std::vector<std::uint32_t> zones;   // the zones (empty: any)
    std::vector<WhoWord> words;         // all of them must be found

    static void fields(auto& self, auto& io)
    {
        io.u64(self.session);
        io.u32(self.account);
        io.u32(self.character, limits::min_character, limits::max_character);
        io.boolean(self.whois);
        io.u8(self.level_min);
        io.u8(self.level_max);
        io.string(self.name, max_chat_target);
        io.string(self.guild, max_chat_target);
        io.u32(self.races);
        io.u32(self.classes);
        io.list(self.zones, max_who_zones);
        io.list(self.words, max_who_strings);
    }
    friend bool operator==(WhoQuery const&, WhoQuery const&) = default;
};

// One player in a /who answer.
struct WhoRow
{
    std::uint32_t guid = limits::min_character;
    std::string name;
    std::string guild; // empty: none
    std::uint8_t level = 1;
    std::uint8_t class_id = 0;
    std::uint8_t race = 0;
    std::uint8_t gender = 0;
    std::uint32_t zone = 0;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.guid, limits::min_character, limits::max_character);
        io.string(self.name, limits::name);
        io.string(self.guild, limits::name);
        io.u8(self.level, 1, 255);
        io.u8(self.class_id);
        io.u8(self.race);
        io.u8(self.gender);
        io.u32(self.zone);
    }
    friend bool operator==(WhoRow const&, WhoRow const&) = default;
};

// the social service → relay (stream): the answer to a /who, sorted by name.
struct WhoResult
{
    static constexpr Opcode opcode{0x2085};
    static constexpr MessageClass message_class = MessageClass::stream;

    std::vector<std::uint64_t> sessions;
    std::vector<WhoRow> rows;
    std::uint32_t total = 0; // every player that matched (the rows stop at the realm's limit)

    static void fields(auto& self, auto& io)
    {
        io.list(self.sessions, max_recipients);
        io.list(self.rows, max_who_rows);
        io.u32(self.total);
    }
    friend bool operator==(WhoResult const&, WhoResult const&) = default;
};

// the social service → relay (stream): the answer to a /whois: the player, its account and where it is. The account's name and
// address are the login service's (the relay, or the administration, asks it).
struct WhoisResult
{
    static constexpr Opcode opcode{0x208D};
    static constexpr MessageClass message_class = MessageClass::stream;

    std::vector<std::uint64_t> sessions;
    bool found = false;
    std::string name; // as asked, when not found
    WhoRow player;
    std::uint32_t account = 0;
    std::uint32_t map = 0;
    std::uint8_t security = 0; // its account's level

    static void fields(auto& self, auto& io)
    {
        io.list(self.sessions, max_recipients);
        io.boolean(self.found);
        io.string(self.name, max_chat_target);
        io.object(self.player);
        io.u32(self.account);
        io.u32(self.map);
        io.u8(self.security);
    }
    friend bool operator==(WhoisResult const&, WhoisResult const&) = default;
};

// ---- Announcements ------------------------------------------------------------------------------------------------

// What an announcement is, for the relay's rendering (where its client shows it).
enum class AnnounceKind : std::uint8_t
{
    system,            // a server message (the chat frame)
    zone_under_attack, // the defense of a zone: `arguments` name the zone
    local_defense,
    gm,                // a game master's announcement: `text` is free text
    server,            // an installation-wide notice (restart, maintenance): the middle of the screen
    ticket,            // a GM ticket's alert, to game masters (TicketAlert): `arguments` are what happened (created,
                       // updated, abandoned, assigned, closed), the ticket's id and its author's name
};

// Who receives an announcement (Announce::scope; the administration's for the installation).
enum class AnnounceScope : std::uint8_t
{
    realm,   // every player of the realm
    faction, // the players of `faction`; `outside_instances`: not those in a dungeon, raid, battleground or arena
    zone,    // the players in `zone`
    gm,      // the accounts of security `min_security` or more
};

// the social service → relay (stream): an announcement for `sessions`: a text of the game side's catalogue by its id and its
// arguments (the relay renders it in the session's language), or a free text (`text_id` 0).
struct AnnounceEvent
{
    static constexpr Opcode opcode{0x208C};
    static constexpr MessageClass message_class = MessageClass::stream;

    std::vector<std::uint64_t> sessions;
    AnnounceKind kind = AnnounceKind::system;
    std::uint32_t text_id = 0;
    std::vector<std::string> arguments;
    std::string text; // text_id 0: the free text
    std::string from; // a game master's announcement: its name

    static void fields(auto& self, auto& io)
    {
        io.list(self.sessions, max_recipients);
        io.enumeration(self.kind, AnnounceKind::ticket);
        io.u32(self.text_id);
        io.strings(self.arguments, max_announce_arguments, max_announce_argument);
        io.string(self.text, max_chat_text);
        io.string(self.from, limits::name);
    }
    friend bool operator==(AnnounceEvent const&, AnnounceEvent const&) = default;
};

// Map → the social service (stream): an announcement to a scope of the map's realm (a GM's .announce, a zone under attack, a
// world event). The social service sends one AnnounceEvent per relay.
struct Announce
{
    static constexpr Opcode opcode{0x2202};
    static constexpr MessageClass message_class = MessageClass::stream;

    std::uint8_t realm = 1;
    AnnounceScope scope = AnnounceScope::realm;
    Faction faction = Faction::alliance; // scope faction
    bool outside_instances = false;      // scope faction
    std::uint32_t zone = 0;              // scope zone
    std::uint8_t min_security = 1;       // scope gm
    AnnounceKind kind = AnnounceKind::system;
    std::uint32_t text_id = 0;
    std::vector<std::string> arguments;
    std::string text;
    std::string from;

    static void fields(auto& self, auto& io)
    {
        io.u8(self.realm, limits::min_realm_id, limits::max_realm_id);
        io.enumeration(self.scope, AnnounceScope::gm);
        io.enumeration(self.faction, Faction::horde);
        io.boolean(self.outside_instances);
        io.u32(self.zone);
        io.u8(self.min_security);
        io.enumeration(self.kind, AnnounceKind::ticket);
        io.u32(self.text_id);
        io.strings(self.arguments, max_announce_arguments, max_announce_argument);
        io.string(self.text, max_chat_text);
        io.string(self.from, limits::name);
    }
    friend bool operator==(Announce const&, Announce const&) = default;
};

// The families, for Registry.h.
using SocialPeopleFamily = TypeList<Contact, WhoRow, WhoWord, ContactCommand, WhoQuery, ContactEvent, WhoResult, AnnounceEvent,
                                    WhoisResult>;
using SocialAnnounceFamily = TypeList<Announce>;

} // namespace msg

[[nodiscard]] constexpr std::string_view to_string(msg::ContactVerb verb) noexcept
{
    switch (verb)
    {
    case msg::ContactVerb::list: return "list";
    case msg::ContactVerb::add_friend: return "add_friend";
    case msg::ContactVerb::remove_friend: return "remove_friend";
    case msg::ContactVerb::set_note: return "set_note";
    case msg::ContactVerb::add_ignore: return "add_ignore";
    case msg::ContactVerb::remove_ignore: return "remove_ignore";
    }
    return "?";
}

[[nodiscard]] constexpr std::string_view to_string(msg::ContactResult result) noexcept
{
    switch (result)
    {
    case msg::ContactResult::friend_added: return "friend_added";
    case msg::ContactResult::friend_removed: return "friend_removed";
    case msg::ContactResult::note_set: return "note_set";
    case msg::ContactResult::ignore_added: return "ignore_added";
    case msg::ContactResult::ignore_removed: return "ignore_removed";
    case msg::ContactResult::not_found: return "not_found";
    case msg::ContactResult::self: return "self";
    case msg::ContactResult::already_friend: return "already_friend";
    case msg::ContactResult::already_ignored: return "already_ignored";
    case msg::ContactResult::not_friend: return "not_friend";
    case msg::ContactResult::not_ignored: return "not_ignored";
    case msg::ContactResult::friends_full: return "friends_full";
    case msg::ContactResult::ignores_full: return "ignores_full";
    case msg::ContactResult::wrong_faction: return "wrong_faction";
    case msg::ContactResult::ignoring_you: return "ignoring_you";
    case msg::ContactResult::unavailable: return "unavailable";
    }
    return "?";
}

} // namespace cm::link
