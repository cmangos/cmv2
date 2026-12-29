// SPDX-License-Identifier: MIT
// Family 0x20xx, guilds: relay ↔ the social service. Neutral both ways
//: the relay decodes its client's guild requests into a GuildCommand, and renders each GuildEvent into
// its client's packets; a realm of any version uses the same messages.
//
//   relay → the social service   GuildCommand (stream): a verb, its target (a character's name as typed), its arguments
//   the social service → relay   GuildEvent (stream): a command's result, an invitation, what happened in the guild (joined,
//                       left, promoted, motd, signed on...), the roster, the guild's information, its log
//
// the social service checks a command on its mirror of the guild and keeps the invitations in progress (lost at
// its restart, as the legacy's); the durable changes go to the store (GuildEdit), which decides again in its
// transaction. The members are told once the change comes back from the store (GuildChanged), never before. A command
// from a session presence does not know yet, or before the character's mirrors came, waits (chat.wait_ms) as a chat
// message does. The guild's creation, its emblem, its bank and charters are the map's (at a NPC), not here.
#pragma once

#include <cm/link/Limits.h>
#include <cm/link/Message.h>
#include <cm/link/Messages.h>
#include <cm/link/msg/Social.h>
#include <cm/link/msg/SocialStore.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace cm::link
{

namespace msg
{

enum class GuildVerb : std::uint8_t
{
    roster,       // the members, online or not
    info,         // the guild's information: name, creation, members, the info text
    query,        // the guild's name and ranks (of `guild` if not 0, else the character's own)
    event_log,    // the guild's log
    invite,       // `target`, by name
    accept,       // the invitation in progress
    decline,      // likewise
    leave,
    remove,       // `target`
    promote,      // `target`
    demote,       // `target`
    set_leader,   // `target`
    motd,         // `text`
    info_text,    // `text`
    public_note,  // `target`, `text`
    officer_note, // `target`, `text`
    rank_add,     // `text`: its name
    rank_edit,    // `rank`, `rights`, `text`: its name
    rank_delete,  // the lowest
    disband,
    rank_bank,    // `rank`'s bank allowance: on `tab`, `rights` (guild_bank_right) and `amount` items per day; with tab
                  // bank_no_tab, `amount` money per day
    permissions,  // the asker's own rank and rights
};

// relay → the social service (stream): a session's guild request.
struct GuildCommand
{
    static constexpr Opcode opcode{0x2006};
    static constexpr MessageClass message_class = MessageClass::stream;

    std::uint64_t session = 0;
    std::uint32_t account = 0;
    std::uint32_t character = limits::min_character;
    GuildVerb verb = GuildVerb::roster;
    std::string target;        // a character's name as typed
    std::uint32_t guild = 0;   // query
    std::uint8_t rank = 0;     // rank_edit
    std::uint32_t rights = 0;  // rank_edit: guild_right bits; rank_bank: guild_bank_right bits
    std::string text;          // motd, info_text, notes, a rank's name
    std::uint8_t tab = 0;      // rank_bank
    std::uint32_t amount = 0;  // rank_bank

    static void fields(auto& self, auto& io)
    {
        io.u64(self.session);
        io.u32(self.account);
        io.u32(self.character, limits::min_character, limits::max_character);
        io.enumeration(self.verb, GuildVerb::permissions);
        io.string(self.target, max_chat_target);
        io.u32(self.guild);
        io.u8(self.rank);
        io.u32(self.rights, 0, guild_right::all);
        io.string(self.text, max_guild_text_bytes);
        io.u8(self.tab);
        io.u32(self.amount);
    }
    friend bool operator==(GuildCommand const&, GuildCommand const&) = default;
};

enum class GuildEventKind : std::uint8_t
{
    result,         // a command's outcome: `verb`, `code`, `name` (the target's, or the guild's)
    invited,        // to the invitee: `actor` invites it into `name` (the guild)
    declined,       // to the inviter: `target` declined
    joined,         // `target` joined
    left,           // `target` left
    removed,        // `actor` removed `target`
    promoted,       // `actor` promoted `target` to `rank` (`name`: the rank's)
    demoted,        // likewise, down
    leader_changed, // `actor` (the former master) handed the guild to `target`
    motd,           // `text`; also to a member coming into the world
    disbanded,      // the guild is no more
    signed_on,      // `target` came into the world
    signed_off,     // `target` left it
    ranks_changed,  // the roster may be asked again: the ranks changed (`ranks`), or a text of it (no `ranks`); `count` ranks
    roster,         // `roster`, `ranks`, `text` (the message of the day), `info`
    info,           // `name`, `text` (the info text), `created_at`, `count` (members)
    query,          // `guild`, `name` (empty: no such guild), `ranks`
    event_log,      // `log`
    permissions,    // `rank`, and `ranks`: this one
};

// A command's outcome (GuildEvent::code): neutral, the relay renders its client's.
enum class GuildCode : std::uint8_t
{
    ok,
    not_in_guild,        // the asker has no guild
    player_not_found,    // `name`: no such character (online, for an invitation)
    not_in_your_guild,   // `name`: not a member
    already_in_guild,    // `name` has a guild
    already_invited,     // `name` has an invitation in progress
    no_invitation,       // accept, decline: none in progress
    no_rights,           // the asker's rank may not
    rank_too_high,       // `name`'s rank is too high for the asker
    rank_too_low,        // `name` is at the lowest rank
    leader_leave,        // the guild master must hand the guild over or disband it
    not_allied,          // the other faction, on a realm that keeps them apart
    ranks_locked,        // 5 to 10 ranks; a rank someone holds is not deleted
    invalid,             // a text too long, a rank that does not exist, the asker itself
    busy,                // the guild changed meanwhile (another officer acted): try again
    unavailable,         // the social service or the store cannot do it now: try again
    ignoring_you,        // `name` ignores the asker
};

// One member in a roster: online members as presence has them, the others as the store last saw them.
struct GuildRosterEntry
{
    std::uint32_t character = limits::min_character;
    std::string name;
    bool online = false;
    bool afk = false;
    bool dnd = false;
    std::uint8_t rank = 0;
    std::uint8_t level = 1;
    std::uint8_t class_id = 0;
    std::uint8_t gender = 0;
    std::uint32_t zone = 0;
    std::uint32_t offline_s = 0; // offline: since how long (a duration)
    std::string public_note;
    std::string officer_note;    // empty unless the asker's rank may see them (view_officer_note)

    static void fields(auto& self, auto& io)
    {
        io.u32(self.character, limits::min_character, limits::max_character);
        io.string(self.name, max_name_bytes);
        io.boolean(self.online);
        io.boolean(self.afk);
        io.boolean(self.dnd);
        io.u8(self.rank);
        io.u8(self.level);
        io.u8(self.class_id);
        io.u8(self.gender);
        io.u32(self.zone);
        io.u32(self.offline_s);
        io.string(self.public_note, max_guild_note_bytes);
        io.string(self.officer_note, max_guild_note_bytes);
    }
    friend bool operator==(GuildRosterEntry const&, GuildRosterEntry const&) = default;
};

// A name in an event: the character, and its name (empty when not known).
struct GuildName
{
    std::uint32_t character = 0;
    std::string name;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.character, 0, limits::max_character);
        io.string(self.name, max_name_bytes);
    }
    friend bool operator==(GuildName const&, GuildName const&) = default;
};

// the social service → relay (stream): one guild event for `sessions` (one copy per relay).
struct GuildEvent
{
    static constexpr Opcode opcode{0x2087};
    static constexpr MessageClass message_class = MessageClass::stream;

    std::vector<std::uint64_t> sessions;
    GuildEventKind kind = GuildEventKind::result;
    GuildVerb verb = GuildVerb::roster;  // result
    GuildCode code = GuildCode::ok;      // result
    std::uint32_t guild = 0;
    std::string name;                    // the guild's, a rank's, or the name a result is about
    GuildName actor;
    GuildName target;
    std::uint8_t rank = 0;
    std::string text;                    // motd, info, roster
    std::string info;                    // roster
    std::int64_t created_at = 0;         // info: Unix seconds
    std::uint32_t count = 0;             // info: members
    std::vector<GuildRank> ranks;        // roster, query
    std::vector<GuildRosterEntry> roster;
    std::vector<GuildLogEntry> log;      // event_log (the characters by GUID: `names` gives theirs)
    std::vector<GuildName> names;        // event_log: the names of the characters it cites

    static void fields(auto& self, auto& io)
    {
        io.list(self.sessions, max_recipients);
        io.enumeration(self.kind, GuildEventKind::permissions);
        io.enumeration(self.verb, GuildVerb::permissions);
        io.enumeration(self.code, GuildCode::ignoring_you);
        io.u32(self.guild);
        io.string(self.name, max_guild_name_bytes);
        io.object(self.actor);
        io.object(self.target);
        io.u8(self.rank);
        io.string(self.text, max_guild_info_bytes);
        io.string(self.info, max_guild_info_bytes);
        io.i64(self.created_at);
        io.u32(self.count);
        io.list(self.ranks, max_guild_rank_count);
        io.list(self.roster, max_guild_members);
        io.list(self.log, max_guild_log);
        io.list(self.names, 2 * max_guild_log);
    }
    friend bool operator==(GuildEvent const&, GuildEvent const&) = default;
};

// The family, for Registry.h.
using SocialGuildFamily = TypeList<GuildCommand, GuildRosterEntry, GuildName, GuildEvent>;

} // namespace msg

[[nodiscard]] constexpr std::string_view to_string(msg::GuildVerb verb) noexcept
{
    switch (verb)
    {
    case msg::GuildVerb::roster: return "roster";
    case msg::GuildVerb::info: return "info";
    case msg::GuildVerb::query: return "query";
    case msg::GuildVerb::event_log: return "event_log";
    case msg::GuildVerb::invite: return "invite";
    case msg::GuildVerb::accept: return "accept";
    case msg::GuildVerb::decline: return "decline";
    case msg::GuildVerb::leave: return "leave";
    case msg::GuildVerb::remove: return "remove";
    case msg::GuildVerb::promote: return "promote";
    case msg::GuildVerb::demote: return "demote";
    case msg::GuildVerb::set_leader: return "set_leader";
    case msg::GuildVerb::motd: return "motd";
    case msg::GuildVerb::info_text: return "info_text";
    case msg::GuildVerb::public_note: return "public_note";
    case msg::GuildVerb::officer_note: return "officer_note";
    case msg::GuildVerb::rank_add: return "rank_add";
    case msg::GuildVerb::rank_edit: return "rank_edit";
    case msg::GuildVerb::rank_bank: return "rank_bank";
    case msg::GuildVerb::rank_delete: return "rank_delete";
    case msg::GuildVerb::disband: return "disband";
    case msg::GuildVerb::permissions: return "permissions";
    }
    return "?";
}

[[nodiscard]] constexpr std::string_view to_string(msg::GuildEventKind kind) noexcept
{
    switch (kind)
    {
    case msg::GuildEventKind::result: return "result";
    case msg::GuildEventKind::invited: return "invited";
    case msg::GuildEventKind::declined: return "declined";
    case msg::GuildEventKind::joined: return "joined";
    case msg::GuildEventKind::left: return "left";
    case msg::GuildEventKind::removed: return "removed";
    case msg::GuildEventKind::promoted: return "promoted";
    case msg::GuildEventKind::demoted: return "demoted";
    case msg::GuildEventKind::leader_changed: return "leader_changed";
    case msg::GuildEventKind::motd: return "motd";
    case msg::GuildEventKind::disbanded: return "disbanded";
    case msg::GuildEventKind::signed_on: return "signed_on";
    case msg::GuildEventKind::signed_off: return "signed_off";
    case msg::GuildEventKind::ranks_changed: return "ranks_changed";
    case msg::GuildEventKind::roster: return "roster";
    case msg::GuildEventKind::info: return "info";
    case msg::GuildEventKind::query: return "query";
    case msg::GuildEventKind::event_log: return "event_log";
    case msg::GuildEventKind::permissions: return "permissions";
    }
    return "?";
}

[[nodiscard]] constexpr std::string_view to_string(msg::GuildCode code) noexcept
{
    switch (code)
    {
    case msg::GuildCode::ok: return "ok";
    case msg::GuildCode::not_in_guild: return "not_in_guild";
    case msg::GuildCode::player_not_found: return "player_not_found";
    case msg::GuildCode::not_in_your_guild: return "not_in_your_guild";
    case msg::GuildCode::already_in_guild: return "already_in_guild";
    case msg::GuildCode::already_invited: return "already_invited";
    case msg::GuildCode::no_invitation: return "no_invitation";
    case msg::GuildCode::no_rights: return "no_rights";
    case msg::GuildCode::rank_too_high: return "rank_too_high";
    case msg::GuildCode::rank_too_low: return "rank_too_low";
    case msg::GuildCode::leader_leave: return "leader_leave";
    case msg::GuildCode::not_allied: return "not_allied";
    case msg::GuildCode::ranks_locked: return "ranks_locked";
    case msg::GuildCode::invalid: return "invalid";
    case msg::GuildCode::busy: return "busy";
    case msg::GuildCode::unavailable: return "unavailable";
    case msg::GuildCode::ignoring_you: return "ignoring_you";
    }
    return "?";
}

} // namespace cm::link
