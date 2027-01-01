// SPDX-License-Identifier: MIT
// Family 0x0Axx: game sessions, the account lock and the account's facts (L7 and
// L8; EnterWorld: L11). A relay opens a session for a client that logged in on the login service (SRP6, port 3724) and then
// reached the relay:
//
//   relay → the login service    RelayHello → RelayWelcome (resync: its open sessions; the reply: the facts of their accounts,
//                       the sessions it must close), RelayServes (state: the realms whose door is open), SessionOpen →
//                       SessionOpened, SessionClose → SessionClosed, EnterWorld → WorldEntry (the character's lease granted to
//                       the process hosting its map)
//   the login service → relay    RelayRealms (state: the realms and their ports), Kick (command), QueueState (state),
//                       AccountFacts (state; to the social service too)
//
// the login service checks the client's proof against the session key the client's login left in its memory, then takes the
// account lock on disk and gives the session to the store (SessionTable) before it answers. At most one game
// session per account in the whole install: a newer one has the older kicked. Beyond the realm's capacity, the
// session waits in the realm's queue (queued, then QueueState until admitted); game masters never wait.
//
// Neutral of the client: the proof is an opaque record tagged with its client family, checked by that
// family's login front end in the login service; for the current families (classic-1.12.1, tbc-2.4.3, wotlk-3.3.5) it is
// client seed (4 bytes), server seed (4 bytes), digest (20 bytes, SHA-1 of the account name, 4 zero bytes, the two
// seeds and the session key).
#pragma once

#include <cm/link/Limits.h>
#include <cm/link/Message.h>
#include <cm/link/Messages.h>
#include <cm/link/msg/Supervision.h>

#include <cstdint>
#include <string>
#include <vector>

namespace cm::link
{

namespace msg
{

inline constexpr std::size_t max_relay_sessions = 0xFFFF; // the sessions of one relay
inline constexpr std::size_t max_session_proof = 256;     // the client's proof, as its family's front end reads it
inline constexpr std::size_t max_session_key = 64;        // a session key (40 bytes for the current families)
inline constexpr std::size_t max_locale = 8;              // the client's locale ("enUS", "frFR")

// --- RelayHello → RelayWelcome (resync) ----------------------------------------------------------------------------

// A session a relay holds, as it declares it at each connection.
struct RelaySession
{
    std::uint64_t session = 1;   // unique per relay, never 0
    std::uint8_t realm = 1;
    std::uint32_t account = 0;
    std::uint32_t character = 0; // the character in the world, 0: none

    static void fields(auto& self, auto& io)
    {
        io.u64(self.session, limits::min_key, limits::max_key);
        io.u8(self.realm, limits::min_realm_id, limits::max_realm_id);
        io.u32(self.account);
        io.u32(self.character);
    }
    friend bool operator==(RelaySession const&, RelaySession const&) = default;
};

// The facts of an account the game side needs (AccountFacts below; also in SessionOpened).
struct AccountFact
{
    std::uint32_t account = 0;
    std::uint8_t security = 0;                // 0 player … 3 administrator
    Expansion expansion = Expansion::classic; // the expansion the account may play
    std::uint32_t mute_remaining_s = 0;       // 0: not muted
    std::uint32_t flags = 0;                  // the account's flags, as stored

    static void fields(auto& self, auto& io)
    {
        io.u32(self.account);
        io.u8(self.security, limits::max_security);
        io.enumeration(self.expansion, Expansion::wotlk);
        io.u32(self.mute_remaining_s);
        io.u32(self.flags);
    }
    friend bool operator==(AccountFact const&, AccountFact const&) = default;
};

struct RelayWelcome
{
    std::vector<AccountFact> facts;      // the accounts of the sessions the login service knows on this relay
    std::vector<std::uint64_t> unknown;  // sessions declared that cannot go on (their account banned, or in another): closed

    static void fields(auto& self, auto& io)
    {
        io.list(self.facts, max_relay_sessions);
        io.list(self.unknown, max_relay_sessions);
    }
    friend bool operator==(RelayWelcome const&, RelayWelcome const&) = default;
};

// relay → the login service (resync): the first message after Welcome, at each connection. Its sessions go on: a login service that
// starts again knows them from here. One it holds on this relay that the relay no longer declares is closed.
struct RelayHello
{
    static constexpr Opcode opcode{0x0A01};
    static constexpr MessageClass message_class = MessageClass::resync;
    using Reply = RelayWelcome;

    std::uint32_t capacity = 0; // the sessions it can hold (0: unknown)
    std::vector<RelaySession> sessions;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.capacity);
        io.list(self.sessions, max_relay_sessions);
    }
    friend bool operator==(RelayHello const&, RelayHello const&) = default;
};

// --- RelayRealms, RelayServes (state) ------------------------------------------------------------------------------

// A realm as its door needs it. Several may have the same port, if they are of different versions of the game: a client says its
// own in its first packet.
struct RelayRealm
{
    std::uint8_t realm = 1;
    std::string name;
    Expansion expansion = Expansion::wotlk;
    std::uint16_t port = 1;
    bool open = false; // its owner wants it open
    std::string motd{}; // the message of the day, its lines apart by a line feed; empty: none

    static void fields(auto& self, auto& io)
    {
        io.u8(self.realm, limits::min_realm_id, limits::max_realm_id);
        io.string(self.name, limits::name);
        io.enumeration(self.expansion, last_expansion);
        io.u16(self.port, std::uint16_t{1}, std::uint16_t{0xFFFF});
        io.boolean(self.open);
        io.string(self.motd, limits::motd);
    }
    friend bool operator==(RelayRealm const&, RelayRealm const&) = default;
};

// the login service → relay (state): every realm, and what its owner allows at the door. At every connection and every change.
struct RelayRealms
{
    static constexpr Opcode opcode{0x0A08};
    static constexpr MessageClass message_class = MessageClass::state;

    std::string address; // the ports are opened on it
    std::uint32_t max_clients = 1;
    std::uint32_t max_per_address = 0; // connections at once (0: no limit)
    std::uint32_t per_address_per_minute = 0;
    std::vector<RelayRealm> realms;

    static void fields(auto& self, auto& io)
    {
        io.string(self.address, limits::address);
        io.u32(self.max_clients, 1, static_cast<std::uint32_t>(max_relay_sessions));
        io.u32(self.max_per_address);
        io.u32(self.per_address_per_minute);
        io.list(self.realms, limits::max_realm_id);
    }
    friend bool operator==(RelayRealms const&, RelayRealms const&) = default;
};

struct RelayDoorState
{
    std::uint8_t realm = 1;
    std::string why_not; // empty: the clients of this realm can come

    static void fields(auto& self, auto& io)
    {
        io.u8(self.realm, limits::min_realm_id, limits::max_realm_id);
        io.string(self.why_not, limits::text);
    }
    friend bool operator==(RelayDoorState const&, RelayDoorState const&) = default;
};

// relay → the login service (state): which realms can be reached. One that cannot is shown offline.
struct RelayServes
{
    static constexpr Opcode opcode{0x0A09};
    static constexpr MessageClass message_class = MessageClass::state;

    std::vector<RelayDoorState> realms;

    static void fields(auto& self, auto& io) { io.list(self.realms, limits::max_realm_id); }
    friend bool operator==(RelayServes const&, RelayServes const&) = default;
};

// --- SessionOpen → SessionOpened (keyed durable write: relay, session) ------------------------------------------

enum class SessionVerdict : std::uint8_t
{
    ok,
    unknown_account,    // no such account (or its deletion was asked)
    no_session_key,     // the account has no session key in the login service's memory: it did not log in (or long ago)
    bad_proof,          // the client's proof does not match the session key, or was used before
    locked_to_other_ip, // the account is locked to another address
    banned,             // the account or the address is banned
    build_refused,      // the realm does not serve this client build
    queued,             // the realm is full: the session waits in its queue (position), QueueState follows
    unavailable,        // not now (an older session of the account is being closed, the store is away): try again later
    realm_closed,       // the realm is closed, or its owner keeps the players out
};

// The session key comes with every verdict decided after a good proof (protocol 5): ok, queued, and the refusals
// locked_to_other_ip, banned, build_refused, unavailable, realm_closed, so that the relay encrypts the refusal and the client shows
// its true reason. Never with unknown_account, no_session_key, bad_proof (the relay answers those in clear).
struct SessionOpened
{
    SessionVerdict verdict = SessionVerdict::unavailable;
    std::uint32_t account = 0;
    std::vector<std::uint8_t> session_key; // after a good proof: the relay encrypts with it (40 bytes today)
    AccountFact facts;                     // with ok and queued
    std::uint32_t queue_position = 0;      // with queued: 1 is next

    static void fields(auto& self, auto& io)
    {
        io.enumeration(self.verdict, SessionVerdict::realm_closed);
        io.u32(self.account);
        io.blob(self.session_key, max_session_key);
        io.object(self.facts);
        io.u32(self.queue_position);
    }
    friend bool operator==(SessionOpened const&, SessionOpened const&) = default;
};

// relay → the login service: a client that logged in reached the relay. Idempotent for its key (relay, session): a retry gets
// the same verdict. While an older session of the account is being kicked, the reply is the error
// `unavailable` with a retry delay: the relay asks again with the same key.
struct SessionOpen
{
    static constexpr Opcode opcode{0x0A02};
    static constexpr MessageClass message_class = MessageClass::durable_keyed;
    using Reply = SessionOpened;

    std::uint64_t session = 1; // unique per relay, never 0
    std::uint8_t realm = 1;     // the one whose door it came to
    std::string client_family;  // "tbc-2.4.3"
    std::uint16_t build = 1;
    std::string account;        // the name the client sent (upper case)
    std::string address;        // the client's address, as text
    std::string locale;         // "enUS"
    std::vector<std::uint8_t> proof;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.session, limits::min_key, limits::max_key);
        io.u8(self.realm, limits::min_realm_id, limits::max_realm_id);
        io.string(self.client_family, limits::name);
        io.u16(self.build, std::uint16_t{1}, std::uint16_t{0xFFFF});
        io.string(self.account, limits::account_name);
        io.string(self.address, limits::address);
        io.string(self.locale, max_locale);
        io.blob(self.proof, max_session_proof);
    }
    friend bool operator==(SessionOpen const&, SessionOpen const&) = default;
};

// --- SessionClose → SessionClosed (keyed durable write: relay, session) -------------------------------------------

enum class CloseReason : std::uint8_t
{
    client_left,
    kicked,
    relay_stopping,
    proof_failed,
};

struct SessionClosed
{
    bool freed = false; // the session held the account lock (or its place in the queue), now free on disk

    static void fields(auto& self, auto& io) { io.boolean(self.freed); }
    friend bool operator==(SessionClosed const&, SessionClosed const&) = default;
};

// relay → the login service: the session ended. Frees the account lock only if this very session holds it (a late close of a
// kicked session never frees its successor's). The character's lease is not touched: its map returns it.
struct SessionClose
{
    static constexpr Opcode opcode{0x0A03};
    static constexpr MessageClass message_class = MessageClass::durable_keyed;
    using Reply = SessionClosed;

    std::uint64_t session = 1;
    CloseReason reason = CloseReason::client_left;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.session, limits::min_key, limits::max_key);
        io.enumeration(self.reason, CloseReason::proof_failed);
    }
    friend bool operator==(SessionClose const&, SessionClose const&) = default;
};

// --- EnterWorld → WorldEntry (keyed durable write: relay, session, character) -----------------------------------

enum class EntryResult : std::uint8_t
{
    ok,          // granted: the relay hands the session to `process` with `epoch`
    busy,        // a previous holder is returning the character: ask again with the same key
    not_found,   // no such character
    not_yours,   // another account's, or another realm's
    deleted,     // the character is deleted
    quarantined, // an administrator must act first
    no_host,     // no ready process hosts the character's map now: refused, pick another or retry
    unavailable, // the store cannot be reached or cannot write: ask again later
    no_session,  // this relay holds no admitted session with this id (closed, kicked, or still queued)
};

struct WorldEntry
{
    EntryResult result = EntryResult::unavailable;
    std::uint64_t process = 0; // with ok: the map process holding the character's lease
    std::uint32_t map = 0;
    std::uint32_t instance = 0; // 0: the map's unique copy
    std::uint64_t epoch = 0;    // with ok: the lease's epoch

    static void fields(auto& self, auto& io)
    {
        io.enumeration(self.result, EntryResult::no_session);
        io.u64(self.process);
        io.u32(self.map);
        io.u32(self.instance);
        io.u64(self.epoch);
    }
    friend bool operator==(WorldEntry const&, WorldEntry const&) = default;
};

// relay → the login service: the client entering the world with a character. The login service reserves it with the store
// (LeaseReserve: a live holder is recalled), picks the process hosting its map, has the lease granted to it
// (LeaseGrant: epoch + 1, on disk), and answers within 2 s. The same key again (relay, session, character) is asked
// again: once granted, the same answer.
struct EnterWorld
{
    static constexpr Opcode opcode{0x0A04};
    static constexpr MessageClass message_class = MessageClass::durable_keyed;
    using Reply = WorldEntry;

    std::uint64_t session = 1;
    std::uint32_t character = limits::min_character;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.session, limits::min_key, limits::max_key);
        io.u32(self.character, limits::min_character, limits::max_character);
    }
    friend bool operator==(EnterWorld const&, EnterWorld const&) = default;
};

// --- Kick (command), QueueState and AccountFacts (state) ---------------------------------------------------------

enum class KickReason : std::uint8_t
{
    banned,
    kicked,
    deleted,
    logged_in_elsewhere,
    shutdown,
};

// the login service → relay (command): end a session (the map saves the character through its logout path). Acked once
// the client is cut off: the account lock is then free. After a ban, stored with the ban: kicked at the
// reconnection of a relay cut meanwhile.
struct Kick
{
    static constexpr Opcode opcode{0x0A05};
    static constexpr MessageClass message_class = MessageClass::command;

    std::uint64_t command_id = 0;
    std::uint64_t session = 0; // 0: every session of `account` on this relay
    std::uint32_t account = 0;
    KickReason reason = KickReason::kicked;
    std::string message;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.command_id);
        io.u64(self.session);
        io.u32(self.account);
        io.enumeration(self.reason, KickReason::shutdown);
        io.string(self.message, limits::reason);
    }
    friend bool operator==(Kick const&, Kick const&) = default;
};

// A queued session's place: 1 is next; 0: admitted (the relay lets its client in).
struct QueuePlace
{
    std::uint64_t session = 1;
    std::uint32_t position = 0;
    std::uint32_t wait_s = 0; // estimated, from the recent admissions; 0: unknown

    static void fields(auto& self, auto& io)
    {
        io.u64(self.session, limits::min_key, limits::max_key);
        io.u32(self.position);
        io.u32(self.wait_s);
    }
    friend bool operator==(QueuePlace const&, QueuePlace const&) = default;
};

// the login service → relay (state): the places of the relay's queued sessions that changed, and those admitted (position 0).
// All of them again at each connection.
struct QueueState
{
    static constexpr Opcode opcode{0x0A06};
    static constexpr MessageClass message_class = MessageClass::state;

    std::vector<QueuePlace> places;

    static void fields(auto& self, auto& io) { io.list(self.places, max_relay_sessions); }
    friend bool operator==(QueueState const&, QueueState const&) = default;
};

// the login service → relay, the social service (state): the facts of accounts, on every change of them (security, mute, expansion,
// flags). A relay gets those of its sessions' accounts (and all of them in RelayWelcome); the social service those of every
// account with a session (`full`: all of them, at each connection).
struct AccountFacts
{
    static constexpr Opcode opcode{0x0A07};
    static constexpr MessageClass message_class = MessageClass::state;

    bool full = false;
    std::vector<AccountFact> accounts;

    static void fields(auto& self, auto& io)
    {
        io.boolean(self.full);
        io.list32(self.accounts, std::size_t{1} << 22);
    }
    friend bool operator==(AccountFacts const&, AccountFacts const&) = default;
};

using SessionFamily = TypeList<RelaySession, AccountFact, RelayWelcome, RelayHello, RelayRealm, RelayRealms, RelayDoorState, RelayServes, SessionOpened, SessionOpen,
                               SessionClosed, SessionClose, WorldEntry, EnterWorld, Kick, QueuePlace, QueueState,
                               AccountFacts>;

} // namespace msg

[[nodiscard]] constexpr std::string_view to_string(msg::SessionVerdict verdict) noexcept
{
    switch (verdict)
    {
    case msg::SessionVerdict::ok: return "ok";
    case msg::SessionVerdict::unknown_account: return "unknown_account";
    case msg::SessionVerdict::no_session_key: return "no_session_key";
    case msg::SessionVerdict::bad_proof: return "bad_proof";
    case msg::SessionVerdict::locked_to_other_ip: return "locked_to_other_ip";
    case msg::SessionVerdict::banned: return "banned";
    case msg::SessionVerdict::build_refused: return "build_refused";
    case msg::SessionVerdict::queued: return "queued";
    case msg::SessionVerdict::unavailable: return "unavailable";
    case msg::SessionVerdict::realm_closed: return "realm_closed";
    }
    return "unknown";
}

[[nodiscard]] constexpr std::string_view to_string(msg::EntryResult result) noexcept
{
    switch (result)
    {
    case msg::EntryResult::ok: return "ok";
    case msg::EntryResult::busy: return "busy";
    case msg::EntryResult::not_found: return "not_found";
    case msg::EntryResult::not_yours: return "not_yours";
    case msg::EntryResult::deleted: return "deleted";
    case msg::EntryResult::quarantined: return "quarantined";
    case msg::EntryResult::no_host: return "no_host";
    case msg::EntryResult::unavailable: return "unavailable";
    case msg::EntryResult::no_session: return "no_session";
    }
    return "unknown";
}

[[nodiscard]] constexpr std::string_view to_string(msg::KickReason reason) noexcept
{
    switch (reason)
    {
    case msg::KickReason::banned: return "banned";
    case msg::KickReason::kicked: return "kicked";
    case msg::KickReason::deleted: return "deleted";
    case msg::KickReason::logged_in_elsewhere: return "logged_in_elsewhere";
    case msg::KickReason::shutdown: return "shutdown";
    }
    return "unknown";
}

} // namespace cm::link
