// SPDX-License-Identifier: MIT
// The tickets to the game masters: what a player writes to them from the help window of its client. The store keeps them. The relay asks
// (0x1640-0x1642), for the character in play of an open session; the game masters read and answer them by the commands of the store. The store
// tells of every change it committed (0x1850): to the social service, which says it to the game masters in the world, and to the relay, which
// says it to the player it is about.
//
//   create   one open ticket for each character: a second is `already_open`, but the same one again (its answer was lost), which is `ok`
//   edit     the character's open ticket: a new text (it is new again for the game masters), abandoned, or its answer was read
//   query    the open ticket of a character, or the one that was answered and not read yet
#pragma once

#include <cm/link/Limits.h>
#include <cm/link/Message.h>

#include <cstdint>
#include <string>

namespace cm::link
{

namespace msg
{

inline constexpr std::size_t max_ticket_text = 4000;   // the client's box: 500 characters, 1999 bytes in 1.12.1
inline constexpr std::size_t max_ticket_answer = 2000; // bytes; the client reads 3999

enum class TicketState : std::uint8_t // in the database: a number never changes
{
    open,
    closed,
    abandoned, // by its author
    answered,  // and its author has not read it yet
};

// As its author's client shows it.
struct TicketShown
{
    std::uint32_t ticket = 1;
    std::uint8_t category = 0; // of 1.12.1's client
    TicketState state = TicketState::open; // or answered
    std::string text;
    std::uint32_t age_s = 0;        // since it was opened
    std::uint32_t oldest_age_s = 0; // of the oldest open one of the realm: how long the wait is
    bool seen = false;              // by a game master
    bool assigned = false;          // to one
    std::string answer;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.ticket, 1, 0xFFFFFFFF);
        io.u8(self.category);
        io.enumeration(self.state, TicketState::answered);
        io.string(self.text, max_ticket_text);
        io.u32(self.age_s);
        io.u32(self.oldest_age_s);
        io.boolean(self.seen);
        io.boolean(self.assigned);
        io.string(self.answer, max_ticket_answer);
    }
    friend bool operator==(TicketShown const&, TicketShown const&) = default;
};

enum class TicketResult : std::uint8_t
{
    ok,
    already_open, // create: the character has an open ticket
    not_found,    // edit: no such ticket; or not a living character of this account on its realm
    unavailable,  // later, with the same key
};

struct TicketDone
{
    TicketResult result = TicketResult::unavailable;
    std::uint32_t ticket = 0; // its number; already_open: that of the other

    static void fields(auto& self, auto& io)
    {
        io.enumeration(self.result, TicketResult::unavailable);
        io.u32(self.ticket);
    }
    friend bool operator==(TicketDone const&, TicketDone const&) = default;
};

// Relay → the store (keyed durable write): a player opens a ticket where it stands. One that was answered is read, then.
struct TicketCreate
{
    static constexpr Opcode opcode{0x1640};
    static constexpr MessageClass message_class = MessageClass::durable_keyed;
    using Reply = TicketDone;

    std::uint64_t key = 0; // idempotency key: non-zero, unique per sender
    std::uint64_t session = 0;
    std::uint32_t account = 0;
    std::uint32_t character = limits::min_character;
    std::uint8_t category = 0;
    std::uint32_t map = 0;
    float x = 0, y = 0, z = 0;
    std::string text;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.key, limits::min_key, limits::max_key);
        io.u64(self.session);
        io.u32(self.account);
        io.u32(self.character, limits::min_character, limits::max_character);
        io.u8(self.category);
        io.u32(self.map);
        io.f32(self.x);
        io.f32(self.y);
        io.f32(self.z);
        io.string(self.text, max_ticket_text);
    }
    friend bool operator==(TicketCreate const&, TicketCreate const&) = default;
};

enum class TicketVerb : std::uint8_t
{
    text,    // a new one
    abandon,
    read,    // the answer was: it is closed
};

// Relay → the store (keyed durable write): the ticket of a character changes.
struct TicketEdit
{
    static constexpr Opcode opcode{0x1641};
    static constexpr MessageClass message_class = MessageClass::durable_keyed;
    using Reply = TicketDone;

    std::uint64_t key = 0; // idempotency key: non-zero, unique per sender
    std::uint64_t session = 0;
    std::uint32_t account = 0;
    std::uint32_t character = limits::min_character;
    TicketVerb verb = TicketVerb::text;
    std::uint8_t category = 0; // text
    std::string text;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.key, limits::min_key, limits::max_key);
        io.u64(self.session);
        io.u32(self.account);
        io.u32(self.character, limits::min_character, limits::max_character);
        io.enumeration(self.verb, TicketVerb::read);
        io.u8(self.category);
        io.string(self.text, max_ticket_text);
    }
    friend bool operator==(TicketEdit const&, TicketEdit const&) = default;
};

struct TicketFound
{
    bool found = false;
    TicketShown ticket;

    static void fields(auto& self, auto& io)
    {
        io.boolean(self.found);
        io.object(self.ticket);
    }
    friend bool operator==(TicketFound const&, TicketFound const&) = default;
};

// Relay → the store (read).
struct TicketQuery
{
    static constexpr Opcode opcode{0x1642};
    static constexpr MessageClass message_class = MessageClass::read;
    using Reply = TicketFound;

    std::uint64_t session = 0;
    std::uint32_t account = 0;
    std::uint32_t character = limits::min_character;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.session);
        io.u32(self.account);
        io.u32(self.character, limits::min_character, limits::max_character);
    }
    friend bool operator==(TicketQuery const&, TicketQuery const&) = default;
};

enum class TicketChange : std::uint8_t
{
    created, // by its author
    updated,
    abandoned,
    taken,    // by a game master: seen, or assigned
    answered, // to be read
    closed,
};

// The store → the social service, and → the relay (stream): a ticket's change, after its commit. Lost with a cut: it is news, never state.
struct TicketAlert
{
    static constexpr Opcode opcode{0x1850};
    static constexpr MessageClass message_class = MessageClass::stream;

    std::uint8_t realm = 1;
    std::uint32_t ticket = 1;
    TicketChange change = TicketChange::created;
    std::uint32_t author = limits::min_character;
    std::string author_name;

    static void fields(auto& self, auto& io)
    {
        io.u8(self.realm, 1, 255);
        io.u32(self.ticket, 1, 0xFFFFFFFF);
        io.enumeration(self.change, TicketChange::closed);
        io.u32(self.author, limits::min_character, limits::max_character);
        io.string(self.author_name, limits::name);
    }
    friend bool operator==(TicketAlert const&, TicketAlert const&) = default;
};

// The families, for Registry.h.
using StoreTicketFamily = TypeList<TicketShown, TicketDone, TicketCreate, TicketEdit, TicketFound, TicketQuery>;
using StoreTicketAlertFamily = TypeList<TicketAlert>;

} // namespace msg

} // namespace cm::link
