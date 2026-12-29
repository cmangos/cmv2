// SPDX-License-Identifier: MIT
// Centre-internal families between the login service and the store (they may change without the game
// side):
//   0x0Cxx  the login service → the store (and later the social service): the peer registry, the session table, confirmed deaths;
//   0x19xx  the login service ↔ the store: character leases (reserve, grant, holder) and the character counts of the realm list.
#pragma once

#include <cm/link/Limits.h>
#include <cm/link/Message.h>
#include <cm/link/Messages.h>
#include <cm/link/msg/Control.h>
#include <cm/link/msg/StoreData.h>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace cm::link
{

namespace msg
{

inline constexpr std::size_t max_registry_peers = 0xFFFF;
inline constexpr std::size_t max_session_changes = 0xFFFF;
inline constexpr std::size_t max_character_counts = std::size_t{1} << 22;

// --- 0x0Cxx: the login service → the store -------------------------------------------------------------------------------

// One identity of the peer registry: a process of the game side (relay, map) or a
// service of the centre, known by its key.
struct RegistryPeer
{
    std::uint64_t id = 0;        // the process id (given by the login service), or the service's id
    PeerRole role = PeerRole::map;
    std::uint8_t realm = 0;      // the realm a relay or a map serves; 0 for the centre's services and nodes
    std::string name;            // for the logs
    std::array<std::uint8_t, 32> key{}; // the fingerprint: SHA-256 of the public key (SPKI DER)

    static void fields(auto& self, auto& io)
    {
        io.u64(self.id);
        io.enumeration(self.role, PeerRole::map);
        io.u8(self.realm);
        io.string(self.name, limits::name);
        io.array(self.key);
    }
    friend bool operator==(RegistryPeer const&, RegistryPeer const&) = default;
};

// the login service → the store, the social service (state): the whole registry, at every connection and at every change; the highest
// version wins. A key that leaves it has its links cut within a second (revocation).
struct PeerRegistry
{
    static constexpr Opcode opcode{0x0C01};
    static constexpr MessageClass message_class = MessageClass::state;

    std::uint64_t version = 0;
    std::vector<RegistryPeer> peers;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.version);
        io.list(self.peers, max_registry_peers);
    }
    friend bool operator==(PeerRegistry const&, PeerRegistry const&) = default;
};

// One open game session, as the store needs it to check a relay's requests.
struct SessionEntry
{
    std::uint64_t relay = 0;   // the relay's process id
    std::uint64_t session = 0; // unique per relay
    std::uint32_t account = 0;
    std::uint8_t security = 0;                  // 0 player … 3 administrator
    Expansion expansion = Expansion::classic;   // the expansion the account may play
    std::string client_family;                  // e.g. "tbc-2.4.3"

    static void fields(auto& self, auto& io)
    {
        io.u64(self.relay);
        io.u64(self.session);
        io.u32(self.account);
        io.u8(self.security, limits::max_security);
        io.enumeration(self.expansion, Expansion::wotlk);
        io.string(self.client_family, limits::name);
    }
    friend bool operator==(SessionEntry const&, SessionEntry const&) = default;
};

struct SessionKey
{
    std::uint64_t relay = 0;
    std::uint64_t session = 0;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.relay);
        io.u64(self.session);
    }
    friend bool operator==(SessionKey const&, SessionKey const&) = default;
};

struct SessionTableApplied
{
    std::uint64_t version = 0;

    static void fields(auto& self, auto& io) { io.u64(self.version); }
    friend bool operator==(SessionTableApplied const&, SessionTableApplied const&) = default;
};

// the login service → the store (state, acknowledged): the sessions opened and closed. The login service sends `SessionOpened` to the
// relay only after the reply, so a relay never asks about a session the store does not know. `full`: the whole
// table (at every connection), replacing what the store had. The reply comes once the change is applied.
struct SessionTable
{
    static constexpr Opcode opcode{0x0C02};
    static constexpr MessageClass message_class = MessageClass::state;
    using Reply = SessionTableApplied;

    std::uint64_t version = 0;
    bool full = false;
    std::vector<SessionEntry> opened;
    std::vector<SessionKey> closed;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.version);
        io.boolean(self.full);
        io.list(self.opened, max_session_changes);
        io.list(self.closed, max_session_changes);
    }
    friend bool operator==(SessionTable const&, SessionTable const&) = default;
};

// the login service → the store (command): the process is gone for good, confirmed by its node. Its character leases are
// freed at once, its id reserves dropped. Acknowledged by CommandAck once that is on disk.
struct ProcessDead
{
    static constexpr Opcode opcode{0x0C03};
    static constexpr MessageClass message_class = MessageClass::command;

    std::uint64_t command_id = 0;
    std::uint64_t process = 0;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.command_id);
        io.u64(self.process);
    }
    friend bool operator==(ProcessDead const&, ProcessDead const&) = default;
};

// The store's answer to a realm: its data have their place, or why not (for people).
struct RealmPlaced
{
    bool done = false;
    std::string why_not;

    static void fields(auto& self, auto& io)
    {
        io.boolean(self.done);
        io.string(self.why_not, limits::text);
    }
    friend bool operator==(RealmPlaced const&, RealmPlaced const&) = default;
};

// the login service → the store: a realm is about to be created (`is_new`: refused when characters of an earlier realm of
// this number are kept), or exists already (at every connection; a store that does not know it takes it in its common database).
// Asked again, it is answered the same.
struct RealmPlace
{
    static constexpr Opcode opcode{0x0C04};
    static constexpr MessageClass message_class = MessageClass::durable_keyed; // its key: the realm
    using Reply = RealmPlaced;

    std::uint8_t realm = 1;
    Expansion expansion = Expansion::wotlk;
    bool is_new = false;
    std::string place;    // as an administrator writes it: a file, "mysql://user@host/game"; empty: the common database
    std::string password; // of the account of that server; empty: none, or the one in `place`

    static void fields(auto& self, auto& io)
    {
        io.u8(self.realm, limits::min_realm_id, limits::max_realm_id);
        io.enumeration(self.expansion, last_expansion);
        io.boolean(self.is_new);
        io.string(self.place, limits::text);
        io.string(self.password, limits::text);
    }
    friend bool operator==(RealmPlace const&, RealmPlace const&) = default;
};

struct AccountErased
{
    bool done = false; // on the disk of every realm: nothing of the account is left there
    std::uint32_t characters = 0; // erased by this request
    std::string why_not; // for people: ask again later

    static void fields(auto& self, auto& io)
    {
        io.boolean(self.done);
        io.u32(self.characters);
        io.string(self.why_not, limits::text);
    }
    friend bool operator==(AccountErased const&, AccountErased const&) = default;
};

// the login service → the store: the account is erased for good, once its last session is closed: all its characters, those that were
// deleted too, on every realm the store has. The login service keeps the account until the answer is `done`, and asks until then.
// Asked again, it finds nothing left.
struct AccountErase
{
    static constexpr Opcode opcode{0x0C05};
    static constexpr MessageClass message_class = MessageClass::durable_keyed; // its key: the account
    using Reply = AccountErased;

    std::uint32_t account = 1;

    static void fields(auto& self, auto& io) { io.u32(self.account, 1, 0xFFFFFFFF); }
    friend bool operator==(AccountErase const&, AccountErase const&) = default;
};

// --- 0x19xx: the login service ↔ the store -------------------------------------------------------------------------------

enum class ReserveResult : std::uint8_t
{
    reserved,    // for this session, ≤ 30 s: grant it now
    busy,        // its holder is returning it (ReturnCharacter sent): retry with the same request
    not_found,   // no such character, or deleted
    not_owner,   // another account's
    wrong_realm, // another realm's
    quarantined, // an administrator must act first
    must_rename, // its player gives it another name first, from the list of its characters
    unavailable, // the store cannot write now (degraded, draining): retry later
};

struct Reserved
{
    ReserveResult result = ReserveResult::unavailable;
    Position position; // where the character is: the login service picks the map process from it
    std::uint64_t epoch = 0; // the current epoch (the grant makes it + 1)

    static void fields(auto& self, auto& io)
    {
        io.enumeration(self.result, ReserveResult::unavailable);
        io.object(self.position);
        io.u64(self.epoch);
    }
    friend bool operator==(Reserved const&, Reserved const&) = default;
};

// the login service → the store: reserve a character for a session entering the world. Checks ownership and
// realm; recalls a live holder. Idempotent for one session (a retry renews the reservation); a newer session's
// reservation replaces an older one's.
struct LeaseReserve
{
    static constexpr Opcode opcode{0x1901};
    static constexpr MessageClass message_class = MessageClass::durable_keyed;
    using Reply = Reserved;

    std::uint32_t character = limits::min_character;
    std::uint32_t account = 0;
    std::uint8_t realm = 1;
    std::uint64_t relay = 0;   // the session: (relay process id, session id)
    std::uint64_t session = 0;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.character, limits::min_character, limits::max_character);
        io.u32(self.account);
        io.u8(self.realm, min_realm, max_realm);
        io.u64(self.relay);
        io.u64(self.session);
    }
    friend bool operator==(LeaseReserve const&, LeaseReserve const&) = default;
};

enum class GrantResult : std::uint8_t
{
    granted,      // on disk: `epoch` is the holder's
    not_reserved, // no live reservation for this session
    busy,         // still held by a live process
    wrong_realm,  // the holder serves another realm than the character's
    unavailable,
};

struct Granted
{
    GrantResult result = GrantResult::unavailable;
    std::uint64_t epoch = 0;

    static void fields(auto& self, auto& io)
    {
        io.enumeration(self.result, GrantResult::unavailable);
        io.u64(self.epoch);
    }
    friend bool operator==(Granted const&, Granted const&) = default;
};

// the login service → the store: grant the reserved character to a map process. Epoch + 1, on disk before the reply.
struct LeaseGrant
{
    static constexpr Opcode opcode{0x1903};
    static constexpr MessageClass message_class = MessageClass::durable_keyed;
    using Reply = Granted;

    std::uint32_t character = limits::min_character;
    std::uint8_t realm = 1;  // a character's number is its realm's
    std::uint64_t relay = 0; // the reservation's session
    std::uint64_t session = 0;
    std::uint64_t holder = 0; // the map process

    static void fields(auto& self, auto& io)
    {
        io.u32(self.character, limits::min_character, limits::max_character);
        io.u8(self.realm, min_realm, max_realm);
        io.u64(self.relay);
        io.u64(self.session);
        io.u64(self.holder);
    }
    friend bool operator==(LeaseGrant const&, LeaseGrant const&) = default;
};

enum class LeaseState : std::uint8_t
{
    free,
    reserved,  // for a session, not granted yet
    held,      // a map process holds it
    recalling, // held, and its holder was asked to return it
};

struct Holder
{
    bool found = false;
    LeaseState state = LeaseState::free;
    std::uint64_t process = 0; // when held
    std::uint64_t epoch = 0;

    static void fields(auto& self, auto& io)
    {
        io.boolean(self.found);
        io.enumeration(self.state, LeaseState::recalling);
        io.u64(self.process);
        io.u64(self.epoch);
    }
    friend bool operator==(Holder const&, Holder const&) = default;
};

// the login service → the store (read): who holds a character now (a command aimed at a stale epoch is re-aimed once).
struct HolderOf
{
    static constexpr Opcode opcode{0x1902};
    static constexpr MessageClass message_class = MessageClass::read;
    using Reply = Holder;

    std::uint32_t character = limits::min_character;
    std::uint8_t realm = 1;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.character, limits::min_character, limits::max_character);
        io.u8(self.realm, min_realm, max_realm);
    }
    friend bool operator==(HolderOf const&, HolderOf const&) = default;
};

struct CharacterCount
{
    std::uint32_t account = 0;
    std::uint8_t realm = 1;
    std::uint8_t count = 0; // living characters of the account on the realm

    static void fields(auto& self, auto& io)
    {
        io.u32(self.account);
        io.u8(self.realm);
        io.u8(self.count);
    }
    friend bool operator==(CharacterCount const&, CharacterCount const&) = default;
};

// the store → the login service (state): the number of characters per account and realm, for the realm list. `full`: every
// account with characters, at every connection (an account absent has none); otherwise the counts that changed
// (0 included), after their commit.
struct CharacterCounts
{
    static constexpr Opcode opcode{0x1904};
    static constexpr MessageClass message_class = MessageClass::state;

    bool full = false;
    std::vector<CharacterCount> counts;

    static void fields(auto& self, auto& io)
    {
        io.boolean(self.full);
        io.list32(self.counts, max_character_counts);
    }
    friend bool operator==(CharacterCounts const&, CharacterCounts const&) = default;
};

struct RealmReady
{
    std::uint8_t realm = 1;

    static void fields(auto& self, auto& io) { io.u8(self.realm, limits::min_realm_id, limits::max_realm_id); }
    friend bool operator==(RealmReady const&, RealmReady const&) = default;
};

// the store → the login service (state): the realms whose data can be used now, at every connection and at every change. One that is
// not there is shown offline.
struct RealmsReady
{
    static constexpr Opcode opcode{0x1905};
    static constexpr MessageClass message_class = MessageClass::state;

    std::vector<RealmReady> realms;

    static void fields(auto& self, auto& io)
    {
        io.list(self.realms, limits::max_realm_id);
    }
    friend bool operator==(RealmsReady const&, RealmsReady const&) = default;
};

// The families, for Registry.h.
using CentrePeersFamily = TypeList<RegistryPeer, PeerRegistry, SessionEntry, SessionKey, SessionTableApplied,
                                   SessionTable, ProcessDead, RealmPlaced, RealmPlace, AccountErased, AccountErase>;
using StoreLoginFamily = TypeList<Reserved, LeaseReserve, Granted, LeaseGrant, Holder, HolderOf, CharacterCount,
                                  CharacterCounts, RealmReady, RealmsReady>;

} // namespace msg

} // namespace cm::link
