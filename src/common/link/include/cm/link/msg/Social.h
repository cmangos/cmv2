// SPDX-License-Identifier: MIT
// Family 0x20xx: relay ↔ the social service. Neutral both ways: the
// relay decodes its client's chat into these commands, and renders the events into its client's packets, in the
// session's language. the social service never reads nor writes a client packet.
//
//   relay → the social service   SocialPlayers, SocialPlayerGone: who plays through it, their accounts' rights; all of them at
//                       every connection. It is the relay that knows whether a client is there, the map where its player is
//                       ChatSend, AddonSend: a session's message (stream: lost in a cut, never replayed)
//                       ChannelCommand: join, leave, list a channel, and its moderation
//   the social service → relay   ChatEvent, AddonEvent, SystemEvent, ChannelEvent: one copy per relay, with that relay's
//                       recipients
//
// Neutral of the client's version too: one realm runs 1.12.1, another 2.4.3 or 3.3.5a, through the same messages; what
// differs by version (languages, channels, the factions' rules) comes from the game data or the realm.
// Defined so far: the chat of whispers and the channels. Contacts, /who, groups, guilds,
// arena teams, LFG and battlefields (0x2003-0x2009, 0x2084-0x208A) come with their code.
//
// Channels: a channel of the game (General, Trade, LocalDefense...) is named by its number in the game data and the
// area whose name fills its pattern ("General - %s"), never by a name: one General per zone, realm and faction, whatever
// the client's language. The relay renders the name in its session's language and keeps, per session,
// which number its client's slot holds; a custom channel is named by its name.
#pragma once

#include <cm/link/Limits.h>
#include <cm/link/Message.h>
#include <cm/link/Messages.h>
#include <cm/link/msg/Session.h> // AccountFact

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace cm::link
{

namespace msg
{

// The text of a message on the link, in bytes: what the clients (1.12.1, 2.4.3 and 3.3.5a alike) let a player type,
// 255 characters, in up to 4 bytes each. The social service keeps the first 255 characters.
inline constexpr std::size_t max_chat_text = 1024;
// A whisper's target (a character name, as typed), or a custom channel's name.
inline constexpr std::size_t max_chat_target = 128;
// A channel's password, as typed (the clients refuse 128 bytes or more).
inline constexpr std::size_t max_channel_password = 128;
// The members listed in one ChannelEvent.
inline constexpr std::size_t max_channel_members = 0xFFFF;
// An add-on's message, its prefix with it, in bytes: the official servers never passed on a longer one.
inline constexpr std::size_t max_addon_text = 255;
// Those of one relay that receive one event.
inline constexpr std::size_t max_recipients = 0xFFFF;
// The longest text of a chat message, in characters (code points): longer texts are cut.
inline constexpr std::size_t chat_characters = 255;

// Who an event is for. A session may have another character by the time it is there: the relay gives it to nobody then; and what comes
// before its character is in the world is given as soon as it is.
struct Recipient
{
    std::uint64_t session = 1;
    std::uint32_t character = limits::min_character;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.session, limits::min_key, limits::max_key);
        io.u32(self.character, limits::min_character, limits::max_character);
    }
    friend bool operator==(Recipient const&, Recipient const&) = default;
};

// Someone who plays through the relay.
struct SocialPlayer
{
    std::uint64_t session = 1;
    std::uint8_t realm = 1;
    std::uint32_t character = limits::min_character;
    AccountFact account; // who may do what, who is muted

    static void fields(auto& self, auto& io)
    {
        io.u64(self.session, limits::min_key, limits::max_key);
        io.u8(self.realm, limits::min_realm_id, limits::max_realm_id);
        io.u32(self.character, limits::min_character, limits::max_character);
        io.object(self.account);
    }
    friend bool operator==(SocialPlayer const&, SocialPlayer const&) = default;
};

// Relay → the social service (state): those who come in (said before their map hears of them), or whose account changed; `full`, at
// every connection: all of them, the others are gone. Before anything these sessions ask.
struct SocialPlayers
{
    static constexpr Opcode opcode{0x200B};
    static constexpr MessageClass message_class = MessageClass::state;

    bool full = false;
    std::vector<SocialPlayer> players;

    static void fields(auto& self, auto& io)
    {
        io.boolean(self.full);
        io.list(self.players, max_relay_sessions);
    }
    friend bool operator==(SocialPlayers const&, SocialPlayers const&) = default;
};

// Relay → the social service (state): this one is out of the world, whatever its map still says of that epoch.
struct SocialPlayerGone
{
    static constexpr Opcode opcode{0x200C};
    static constexpr MessageClass message_class = MessageClass::state;

    std::uint64_t session = 1;
    std::uint64_t epoch = 0; // under which its character was given to the map; 0: it was not
    bool quit = false;       // its map said that its player left the game; otherwise it was cut, or put out

    static void fields(auto& self, auto& io)
    {
        io.u64(self.session, limits::min_key, limits::max_key);
        io.u64(self.epoch);
        io.boolean(self.quit);
    }
    friend bool operator==(SocialPlayerGone const&, SocialPlayerGone const&) = default;
};

// The kind of a chat message a session sends (the client's chat types that reach the social service).
enum class ChatType : std::uint8_t
{
    whisper,
    party,
    raid,
    raid_leader,
    raid_warning, // outside battlegrounds (in one, the map has it)
    guild,
    officer,
    channel,
};

// The kind of a chat event a relay renders for its sessions.
enum class ChatEventType : std::uint8_t
{
    whisper,        // to the receiver: `sender` whispered `text`
    whisper_inform, // to the sender of a whisper: `sender` names the receiver ("To X: text")
    afk,            // to the sender of a whisper: `sender` is away; `text` is their message
    dnd,            // likewise, busy
    party,
    raid,
    raid_leader,
    raid_warning,
    guild,
    officer,
    channel,
    party_leader,   // party: its leader says it; the versions that make no difference show it as the others
};

// Who an event is from (or about: the receiver of a whisper, in its `whisper_inform`), with the tags a client shows.
struct Speaker
{
    std::uint32_t guid = limits::min_character;
    std::string name;
    bool gm = false;  // the game master badge
    bool afk = false;
    bool dnd = false;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.guid, limits::min_character, limits::max_character);
        io.string(self.name, limits::name);
        io.boolean(self.gm);
        io.boolean(self.afk);
        io.boolean(self.dnd);
    }
    friend bool operator==(Speaker const&, Speaker const&) = default;
};

// A channel, as both sides name it (see the top): a channel of the game by its number in the game data and, in events,
// the area whose name fills its pattern; or a custom channel by its name.
struct ChannelRef
{
    std::uint32_t game = 0; // the game data's channel number; 0: a custom channel
    std::uint32_t zone = 0; // a channel of the game, in events and in a 1.12.1 client's join: the area whose name fills its pattern (0: none)
    std::string name;       // a custom channel: its name as created (commands: as typed)

    static void fields(auto& self, auto& io)
    {
        io.u32(self.game);
        io.u32(self.zone);
        io.string(self.name, max_chat_target);
    }
    friend bool operator==(ChannelRef const&, ChannelRef const&) = default;
};

// Relay → the social service (stream): a session's chat message. The relay names its session; the social service checks that the
// session, the account and the character are the ones presence knows for this relay.
struct ChatSend
{
    static constexpr Opcode opcode{0x2001};
    static constexpr MessageClass message_class = MessageClass::stream;

    std::uint64_t session = 0; // the relay's session id
    std::uint32_t account = 0;
    std::uint32_t character = limits::min_character;
    ChatType type = ChatType::whisper;
    std::uint32_t language = 0; // a language of the game data (0: universal)
    std::uint32_t channel = 0;  // type channel: a channel of the game by its number; 0: the custom channel `target`
    std::string target;         // whisper: the character's name, as typed; a custom channel: its name
    std::string text;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.session);
        io.u32(self.account);
        io.u32(self.character, limits::min_character, limits::max_character);
        io.enumeration(self.type, ChatType::channel);
        io.u32(self.language);
        io.u32(self.channel);
        io.string(self.target, max_chat_target);
        io.string(self.text, max_chat_text);
    }
    friend bool operator==(ChatSend const&, ChatSend const&) = default;
};

// Relay → the social service (stream): an addon message, "prefix TAB message" in the bytes its client sent: add-ons put in it what they want,
// not always a text. Neither muted nor flood-controlled, never answered with an inform
// nor an away message; the first dropped under pressure.
struct AddonSend
{
    static constexpr Opcode opcode{0x200A};
    static constexpr MessageClass message_class = MessageClass::stream;
    static constexpr Priority message_priority = Priority::p3;

    std::uint64_t session = 0;
    std::uint32_t account = 0;
    std::uint32_t character = limits::min_character;
    ChatType type = ChatType::whisper;
    std::string target;
    std::vector<std::uint8_t> text;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.session);
        io.u32(self.account);
        io.u32(self.character, limits::min_character, limits::max_character);
        io.enumeration(self.type, ChatType::channel);
        io.string(self.target, max_chat_target);
        io.blob(self.text, max_addon_text);
    }
    friend bool operator==(AddonSend const&, AddonSend const&) = default;
};

// the social service → relay (stream): a chat event, once per relay.
struct ChatEvent
{
    static constexpr Opcode opcode{0x2081};
    static constexpr MessageClass message_class = MessageClass::stream;

    std::vector<Recipient> to;
    ChatEventType type = ChatEventType::whisper;
    std::uint32_t language = 0; // whispers: always 0 (universal: every receiver reads them)
    Speaker sender;
    std::string text;
    ChannelRef channel; // type channel: the channel (its zone as the receivers' slot names it)

    static void fields(auto& self, auto& io)
    {
        io.list(self.to, max_recipients);
        io.enumeration(self.type, ChatEventType::party_leader);
        io.u32(self.language);
        io.object(self.sender);
        io.string(self.text, max_chat_text);
        io.object(self.channel);
    }
    friend bool operator==(ChatEvent const&, ChatEvent const&) = default;
};

// the social service → relay (stream): an addon message.
struct AddonEvent
{
    static constexpr Opcode opcode{0x208B};
    static constexpr MessageClass message_class = MessageClass::stream;
    static constexpr Priority message_priority = Priority::p3;

    std::vector<Recipient> to;
    ChatType type = ChatType::whisper;
    Speaker sender;
    std::vector<std::uint8_t> text; // as it was sent

    static void fields(auto& self, auto& io)
    {
        io.list(self.to, max_recipients);
        io.enumeration(self.type, ChatType::channel);
        io.object(self.sender);
        io.blob(self.text, max_addon_text);
    }
    friend bool operator==(AddonEvent const&, AddonEvent const&) = default;
};

// What a SystemEvent tells: a typed result the relay renders in its client's terms and the session's language.
enum class SystemKind : std::uint8_t
{
    player_not_found,   // `name`: no such character online on this realm (or one that does not take whispers)
    wrong_faction,      // a whisper to the other faction, on a realm that keeps them apart
    muted,              // the account is muted: `remaining_ms` left
    language_not_known, // the character does not speak the language it used
    chat_unavailable,   // the social service could not take the message (its session not known in time): try again
    // What it said to `chat` was heard by nobody. A party or a raid: it is in none (3.3.5a). A guild or its officers: it has no guild;
    // with a `name`, its guild's, where its rank may not speak so.
    not_in_group,
};

// the social service → relay (stream): a notice.
struct SystemEvent
{
    static constexpr Opcode opcode{0x2083};
    static constexpr MessageClass message_class = MessageClass::stream;

    std::vector<Recipient> to;
    SystemKind kind = SystemKind::player_not_found;
    std::string name;               // player_not_found: the name asked; not_in_group: the guild's
    std::uint32_t remaining_ms = 0; // muted: how long (a duration)
    ChatType chat = ChatType::party; // not_in_group

    static void fields(auto& self, auto& io)
    {
        io.list(self.to, max_recipients);
        io.enumeration(self.kind, SystemKind::not_in_group);
        io.string(self.name, max_chat_target);
        io.u32(self.remaining_ms);
        io.enumeration(self.chat, ChatType::channel);
    }
    friend bool operator==(SystemEvent const&, SystemEvent const&) = default;
};

// What a session asks of a channel (the client's channel requests, neutral).
enum class ChannelVerb : std::uint8_t
{
    join,          // `argument`: the password
    leave,
    list,          // the members, for the chat frame
    roster,        // the members, for the channels pane
    member_count,  // the number of members
    password,      // `argument`: the new password (empty: none)
    set_owner,     // `target`
    owner,         // who owns it
    moderator,     // `target`
    unmoderator,   // `target`
    mute,          // `target`
    unmute,        // `target`
    invite,        // `target`
    kick,          // `target`
    ban,           // `target`
    unban,         // `target`
    announcements, // toggles the join and leave notices
    moderate,      // toggles moderation: only moderators speak
    // The relay's own, for a custom channel its client is in, on a new connection: `argument`: the password it gave, `rights`: what
    // it had. A social service that starts again makes the channel anew; one that was there keeps what it knows.
    resume,
};

// A member's rights in a channel (ChannelMember::flags): neutral bits, the relay renders its client's.
namespace channel_flag
{
inline constexpr std::uint8_t owner = 0x01;
inline constexpr std::uint8_t moderator = 0x02;
inline constexpr std::uint8_t muted = 0x04; // may not speak
inline constexpr std::uint8_t all = 0x07;
} // namespace channel_flag

// Relay → the social service (stream): a session's channel request. The channel: a channel of the game by its number (its zone
// is the player's, the social service knows it; 1.12.1's client says it), or a custom channel by name. The outcome comes back as ChannelEvents.
struct ChannelCommand
{
    static constexpr Opcode opcode{0x2002};
    static constexpr MessageClass message_class = MessageClass::stream;

    std::uint64_t session = 0;
    std::uint32_t account = 0;
    std::uint32_t character = limits::min_character;
    ChannelVerb verb = ChannelVerb::join;
    ChannelRef channel;
    std::string target;   // a character's name, as typed
    std::string argument; // join, password, resume: the password
    std::uint8_t rights = 0; // resume: channel_flag bits

    static void fields(auto& self, auto& io)
    {
        io.u64(self.session);
        io.u32(self.account);
        io.u32(self.character, limits::min_character, limits::max_character);
        io.enumeration(self.verb, ChannelVerb::resume);
        io.object(self.channel);
        io.string(self.target, max_chat_target);
        io.string(self.argument, max_channel_password);
        io.u8(self.rights, 0, channel_flag::all);
    }
    friend bool operator==(ChannelCommand const&, ChannelCommand const&) = default;
};

// A player in a channel event: who it is about, its rights.
struct ChannelMember
{
    std::uint32_t guid = 0; // 0: none
    std::string name;
    std::uint8_t flags = 0; // channel_flag bits

    static void fields(auto& self, auto& io)
    {
        io.u32(self.guid, 0, limits::max_character);
        io.string(self.name, limits::name);
        io.u8(self.flags, 0, channel_flag::all);
    }
    friend bool operator==(ChannelMember const&, ChannelMember const&) = default;
};

// What happened in a channel, for those named. The kinds follow the game's channel notices (every version has
// them), in the contract's own terms.
enum class ChannelEventKind : std::uint8_t
{
    joined,                // `player` joined (announcements on)
    left,                  // `player` left (announcements on)
    you_joined,            // to the session: it is in the channel (sent again when a zone change renames it); `player`: itself
    you_left,              // to the session: it is out (`suspended`: the slot stays, as Trade outside the cities)
    wrong_password,
    not_member,
    not_moderator,
    password_changed,      // by `player`
    owner_changed,         // `player` owns it now
    player_not_found,      // `name`
    not_owner,
    channel_owner,         // `name` owns it (empty: nobody)
    mode_change,           // `player`'s rights went from `old_flags` to `player.flags`
    announcements_on,      // by `player`
    announcements_off,
    moderation_on,
    moderation_off,
    muted,                 // to the session: it may not speak here
    player_kicked,         // `player`, by `other`
    banned,                // to the session: it is banned from the channel
    player_banned,         // `player`, by `other`
    player_unbanned,       // `player`, by `other`
    player_not_banned,     // `name`
    player_already_member, // `player`
    invite,                // to the invited session: `player` invites it
    invite_wrong_faction,
    wrong_faction,
    invalid_name,
    not_moderated,
    player_invited,        // `name` was invited
    player_invite_banned,  // `name` is banned there
    throttled,
    not_in_area,           // the channel is not available in this zone (Trade outside the cities)
    not_in_lfg,            // reserved to players looking for a group
    list,                  // `members` (`display`: for the channels pane), `count`
    member_count,          // `count`
};

// the social service → relay (stream): a channel event, once per relay.
struct ChannelEvent
{
    static constexpr Opcode opcode{0x2082};
    static constexpr MessageClass message_class = MessageClass::stream;

    std::vector<Recipient> to;
    ChannelEventKind kind = ChannelEventKind::you_joined;
    ChannelRef channel;
    ChannelMember player;    // who it is about
    ChannelMember other;     // kicked, banned, unbanned: by whom
    std::uint8_t old_flags = 0; // mode_change: `player`'s rights before
    std::string name;        // player_not_found, channel_owner, player_not_banned, player_invited...: the name
    bool suspended = false;  // you_left
    bool display = false;    // list: for the channels pane
    std::uint32_t count = 0; // list, member_count, you_joined: the members
    std::vector<ChannelMember> members; // list

    static void fields(auto& self, auto& io)
    {
        io.list(self.to, max_recipients);
        io.enumeration(self.kind, ChannelEventKind::member_count);
        io.object(self.channel);
        io.object(self.player);
        io.object(self.other);
        io.u8(self.old_flags, 0, channel_flag::all);
        io.string(self.name, max_chat_target);
        io.boolean(self.suspended);
        io.boolean(self.display);
        io.u32(self.count);
        io.list(self.members, max_channel_members);
    }
    friend bool operator==(ChannelEvent const&, ChannelEvent const&) = default;
};

// The family, for Registry.h.
using SocialRelayFamily = TypeList<Recipient, SocialPlayer, SocialPlayers, SocialPlayerGone, Speaker, ChannelRef, ChannelMember, ChatSend, AddonSend, ChannelCommand, ChatEvent,
                                   AddonEvent, SystemEvent, ChannelEvent>;

} // namespace msg

[[nodiscard]] constexpr std::string_view to_string(msg::ChatType type) noexcept
{
    switch (type)
    {
    case msg::ChatType::whisper: return "whisper";
    case msg::ChatType::party: return "party";
    case msg::ChatType::raid: return "raid";
    case msg::ChatType::raid_leader: return "raid_leader";
    case msg::ChatType::raid_warning: return "raid_warning";
    case msg::ChatType::guild: return "guild";
    case msg::ChatType::officer: return "officer";
    case msg::ChatType::channel: return "channel";
    }
    return "?";
}

[[nodiscard]] constexpr std::string_view to_string(msg::SystemKind kind) noexcept
{
    switch (kind)
    {
    case msg::SystemKind::player_not_found: return "player_not_found";
    case msg::SystemKind::wrong_faction: return "wrong_faction";
    case msg::SystemKind::muted: return "muted";
    case msg::SystemKind::language_not_known: return "language_not_known";
    case msg::SystemKind::chat_unavailable: return "chat_unavailable";
    case msg::SystemKind::not_in_group: return "not_in_group";
    }
    return "?";
}

[[nodiscard]] constexpr std::string_view to_string(msg::ChannelVerb verb) noexcept
{
    switch (verb)
    {
    case msg::ChannelVerb::join: return "join";
    case msg::ChannelVerb::leave: return "leave";
    case msg::ChannelVerb::list: return "list";
    case msg::ChannelVerb::roster: return "roster";
    case msg::ChannelVerb::member_count: return "member_count";
    case msg::ChannelVerb::password: return "password";
    case msg::ChannelVerb::set_owner: return "set_owner";
    case msg::ChannelVerb::owner: return "owner";
    case msg::ChannelVerb::moderator: return "moderator";
    case msg::ChannelVerb::unmoderator: return "unmoderator";
    case msg::ChannelVerb::mute: return "mute";
    case msg::ChannelVerb::unmute: return "unmute";
    case msg::ChannelVerb::invite: return "invite";
    case msg::ChannelVerb::kick: return "kick";
    case msg::ChannelVerb::ban: return "ban";
    case msg::ChannelVerb::unban: return "unban";
    case msg::ChannelVerb::announcements: return "announcements";
    case msg::ChannelVerb::moderate: return "moderate";
    case msg::ChannelVerb::resume: return "resume";
    }
    return "?";
}

[[nodiscard]] constexpr std::string_view to_string(msg::ChannelEventKind kind) noexcept
{
    switch (kind)
    {
    case msg::ChannelEventKind::joined: return "joined";
    case msg::ChannelEventKind::left: return "left";
    case msg::ChannelEventKind::you_joined: return "you_joined";
    case msg::ChannelEventKind::you_left: return "you_left";
    case msg::ChannelEventKind::wrong_password: return "wrong_password";
    case msg::ChannelEventKind::not_member: return "not_member";
    case msg::ChannelEventKind::not_moderator: return "not_moderator";
    case msg::ChannelEventKind::password_changed: return "password_changed";
    case msg::ChannelEventKind::owner_changed: return "owner_changed";
    case msg::ChannelEventKind::player_not_found: return "player_not_found";
    case msg::ChannelEventKind::not_owner: return "not_owner";
    case msg::ChannelEventKind::channel_owner: return "channel_owner";
    case msg::ChannelEventKind::mode_change: return "mode_change";
    case msg::ChannelEventKind::announcements_on: return "announcements_on";
    case msg::ChannelEventKind::announcements_off: return "announcements_off";
    case msg::ChannelEventKind::moderation_on: return "moderation_on";
    case msg::ChannelEventKind::moderation_off: return "moderation_off";
    case msg::ChannelEventKind::muted: return "muted";
    case msg::ChannelEventKind::player_kicked: return "player_kicked";
    case msg::ChannelEventKind::banned: return "banned";
    case msg::ChannelEventKind::player_banned: return "player_banned";
    case msg::ChannelEventKind::player_unbanned: return "player_unbanned";
    case msg::ChannelEventKind::player_not_banned: return "player_not_banned";
    case msg::ChannelEventKind::player_already_member: return "player_already_member";
    case msg::ChannelEventKind::invite: return "invite";
    case msg::ChannelEventKind::invite_wrong_faction: return "invite_wrong_faction";
    case msg::ChannelEventKind::wrong_faction: return "wrong_faction";
    case msg::ChannelEventKind::invalid_name: return "invalid_name";
    case msg::ChannelEventKind::not_moderated: return "not_moderated";
    case msg::ChannelEventKind::player_invited: return "player_invited";
    case msg::ChannelEventKind::player_invite_banned: return "player_invite_banned";
    case msg::ChannelEventKind::throttled: return "throttled";
    case msg::ChannelEventKind::not_in_area: return "not_in_area";
    case msg::ChannelEventKind::not_in_lfg: return "not_in_lfg";
    case msg::ChannelEventKind::list: return "list";
    case msg::ChannelEventKind::member_count: return "member_count";
    }
    return "?";
}

} // namespace cm::link
