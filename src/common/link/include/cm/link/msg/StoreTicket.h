// SPDX-License-Identifier: MIT
// GM tickets: the store keeps them, the maps ask (0x1640-0x1642, map →
// the store: the map knows where the player stands, and the game masters' commands run there), and the store tells
// the social service of every change it committed (0x1850), which alerts the game masters in the world of the realm.
//
//   create   one open ticket per character (as the original servers): a second gets `already_open`, and the map
//            offers an edit instead. The ticket id comes from the store, unique on the install, never reused.
//   edit     the author's verbs: `text` (a new text: the ticket is new again for the game masters), `abandon`; a game
//            master's: `seen`, `assign` (to the account given), `unassign`, `note` (a line added to the notes),
//            `close` (with its conclusion). A closed or abandoned ticket takes no verb (`closed`). Whether the sender
//            may use a game master's verb is the map's to check (it holds the account's security).
//   query    one character's open ticket, or every open ticket of the realm (a game master's list), oldest first.
//
// Texts are the players' and game masters' own, stored as sent (≤ the bounds below), never read by the centre.
#pragma once

#include <cm/link/Limits.h>
#include <cm/link/Message.h>

#include <cstdint>
#include <string>
#include <vector>

namespace cm::link
{

namespace msg
{

inline constexpr std::size_t max_ticket_text_bytes = 4000;   // the client's box (500 characters, up to 8 bytes each)
inline constexpr std::size_t max_ticket_notes_bytes = 16000; // a ticket's notes, every line added
inline constexpr std::size_t max_ticket_list = 1000;         // the open tickets of a list (the oldest first)
inline constexpr std::size_t max_ticket_locale_bytes = 8;

enum class TicketState : std::uint8_t
{
    open,
    closed,
    abandoned,
};

// A ticket as the store keeps it.
struct TicketView
{
    std::uint32_t ticket = 1;
    std::uint32_t author = limits::min_character;
    std::string author_name;
    std::uint8_t category = 0; // the client family's category
    TicketState state = TicketState::open;
    std::string locale;
    std::uint32_t map = 0;
    float x = 0, y = 0, z = 0, orientation = 0;
    std::string text;
    std::int64_t created_at = 0; // Unix seconds
    std::int64_t updated_at = 0; // the author's last text
    std::int64_t seen_at = 0;    // 0: never opened by a game master since (or ever)
    std::uint32_t assignee = 0;  // a game master's account; 0: nobody
    std::string conclusion;
    std::string notes;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.ticket, 1, 0xFFFFFFFF);
        io.u32(self.author, limits::min_character, limits::max_character);
        io.string(self.author_name, limits::name);
        io.u8(self.category);
        io.enumeration(self.state, TicketState::abandoned);
        io.string(self.locale, max_ticket_locale_bytes);
        io.u32(self.map);
        io.f32(self.x);
        io.f32(self.y);
        io.f32(self.z);
        io.f32(self.orientation);
        io.string(self.text, max_ticket_text_bytes);
        io.i64(self.created_at);
        io.i64(self.updated_at);
        io.i64(self.seen_at);
        io.u32(self.assignee);
        io.string(self.conclusion, max_ticket_text_bytes);
        io.string(self.notes, max_ticket_notes_bytes);
    }
    friend bool operator==(TicketView const&, TicketView const&) = default;
};

enum class TicketResult : std::uint8_t
{
    ok,
    already_open, // create: the character has an open ticket
    not_found,    // no such living character on the realm; no such open ticket
    wrong_realm,  // the character or the ticket is another realm's
    not_author,   // an author's verb (text, abandon) for another character's ticket
    closed,       // the ticket is closed or abandoned
    too_long,     // a note beyond the notes' bound
    unavailable,  // try later, with the same key
};

struct TicketDone
{
    TicketResult result = TicketResult::unavailable;
    std::uint32_t ticket = 0; // ok: the ticket's id

    static void fields(auto& self, auto& io)
    {
        io.enumeration(self.result, TicketResult::unavailable);
        io.u32(self.ticket);
    }
    friend bool operator==(TicketDone const&, TicketDone const&) = default;
};

// map → the store (keyed durable write): a player opens a ticket where it stands. Answered after the commit.
struct TicketCreate
{
    static constexpr Opcode opcode{0x1640};
    static constexpr MessageClass message_class = MessageClass::durable_keyed;
    using Reply = TicketDone;

    std::uint64_t key = 0; // idempotency key: non-zero, unique per sender
    std::uint32_t character = limits::min_character;
    std::uint8_t category = 0;
    std::string locale;
    std::uint32_t map = 0;
    float x = 0, y = 0, z = 0, orientation = 0;
    std::string text;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.key, limits::min_key, limits::max_key);
        io.u32(self.character, limits::min_character, limits::max_character);
        io.u8(self.category);
        io.string(self.locale, max_ticket_locale_bytes);
        io.u32(self.map);
        io.f32(self.x);
        io.f32(self.y);
        io.f32(self.z);
        io.f32(self.orientation);
        io.string(self.text, max_ticket_text_bytes);
    }
    friend bool operator==(TicketCreate const&, TicketCreate const&) = default;
};

enum class TicketVerb : std::uint8_t
{
    text,     // the author: a new text
    abandon,  // the author
    seen,     // a game master opened it
    assign,   // to `account`
    unassign,
    note,     // a line added to the notes
    close,    // with its conclusion (`text`)
};

// map → the store (keyed durable write): a change of a ticket. Answered after the commit.
struct TicketEdit
{
    static constexpr Opcode opcode{0x1641};
    static constexpr MessageClass message_class = MessageClass::durable_keyed;
    using Reply = TicketDone;

    std::uint64_t key = 0; // idempotency key: non-zero, unique per sender
    std::uint32_t ticket = 0;    // 0: the open ticket of `character` (the author's verbs)
    std::uint32_t character = 0; // the author (text, abandon); else the game master's character, or 0 (a console)
    std::uint32_t account = 0;   // assign: the game master's account
    TicketVerb verb = TicketVerb::text;
    std::string text;            // text, note, close

    static void fields(auto& self, auto& io)
    {
        io.u64(self.key, limits::min_key, limits::max_key);
        io.u32(self.ticket);
        io.u32(self.character, 0, limits::max_character);
        io.u32(self.account);
        io.enumeration(self.verb, TicketVerb::close);
        io.string(self.text, max_ticket_text_bytes);
    }
    friend bool operator==(TicketEdit const&, TicketEdit const&) = default;
};

struct TicketList
{
    std::vector<TicketView> tickets;
    std::uint32_t total = 0; // the open tickets that matched (the list stops at max_ticket_list)

    static void fields(auto& self, auto& io)
    {
        io.list(self.tickets, max_ticket_list);
        io.u32(self.total);
    }
    friend bool operator==(TicketList const&, TicketList const&) = default;
};

// map → the store (read): the open ticket of `character`, or of the realm (character 0), oldest first.
struct TicketQuery
{
    static constexpr Opcode opcode{0x1642};
    static constexpr MessageClass message_class = MessageClass::read;
    using Reply = TicketList;

    std::uint32_t character = 0; // 0: every open ticket of the realm
    std::uint32_t ticket = 0;    // not 0: this one, open or not

    static void fields(auto& self, auto& io)
    {
        io.u32(self.character, 0, limits::max_character);
        io.u32(self.ticket);
    }
    friend bool operator==(TicketQuery const&, TicketQuery const&) = default;
};

enum class TicketChange : std::uint8_t
{
    created,
    updated,   // a new text from its author
    abandoned,
    assigned,
    closed,
};

// the store → the social service (stream): a ticket's change, after its commit. The social service alerts the game masters in the world of
// the realm (AnnounceEvent of kind `ticket`). Lost with a cut: an alert, never state (the list is the store's).
struct TicketAlert
{
    static constexpr Opcode opcode{0x1850};
    static constexpr MessageClass message_class = MessageClass::stream;

    std::uint8_t realm = 1;
    std::uint32_t ticket = 1;
    TicketChange change = TicketChange::created;
    std::uint32_t author = limits::min_character;
    std::string author_name;
    std::uint8_t category = 0;

    static void fields(auto& self, auto& io)
    {
        io.u8(self.realm, 1, 255);
        io.u32(self.ticket, 1, 0xFFFFFFFF);
        io.enumeration(self.change, TicketChange::closed);
        io.u32(self.author, limits::min_character, limits::max_character);
        io.string(self.author_name, limits::name);
        io.u8(self.category);
    }
    friend bool operator==(TicketAlert const&, TicketAlert const&) = default;
};

// The families, for Registry.h.
using StoreTicketFamily = TypeList<TicketView, TicketDone, TicketCreate, TicketEdit, TicketList, TicketQuery>;
using StoreTicketAlertFamily = TypeList<TicketAlert>;

} // namespace msg

} // namespace cm::link
