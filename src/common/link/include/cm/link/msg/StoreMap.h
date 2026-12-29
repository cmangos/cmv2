// SPDX-License-Identifier: MIT
// The families between a map process and the store:
//   0x10xx  leases and loads: StoreHello (resync, with the creation catalogue), ReturnCharacter, LoadCharacter
//           (0x1007), Handover (0x1008), CharacterRefused (0x1009);
//   0x11xx  numbered character writes: CharacterWrite (0x1103), CharacterWrites (0x1104), acknowledged by DurableAck /
//           WriteRefused (msg/Control.h);
//   0x12xx  durable identifiers: IdReserve.
// A character crosses the wire as the rows of its domains (msg/StoreData.h, msg/gen/CharacterRows.h). The opcodes of
// the first format, opaque blocks per domain (0x1002, 0x1005, 0x1006, 0x1101, 0x1102), are retired.
#pragma once

#include <cm/link/Limits.h>
#include <cm/link/Message.h>
#include <cm/link/Messages.h>
#include <cm/link/msg/Realm.h>
#include <cm/link/msg/StoreData.h>

#include <cstdint>
#include <string>
#include <vector>

namespace cm::link
{

namespace msg
{

inline constexpr std::size_t max_held_leases = 0xFFFF;  // characters one map process holds
inline constexpr std::size_t max_writes_together = 16;  // characters in one CharacterWrites
inline constexpr std::size_t max_consumed = 16;         // item entries one CharacterWrites declares consumed
inline constexpr std::size_t max_catalogue_races = 64;
inline constexpr std::size_t max_catalogue_classes = 64;
inline constexpr std::size_t max_catalogue_starts = 1024;
inline constexpr std::uint32_t max_id_reserve = 1'000'000; // ids in one IdReserve

// --- The creation catalogue (the user decision of 2026-12-16, character creation) ------

// A playable race of the expansion: its faction (one faction per account on a PvP realm, creation closed per
// faction) and the expansion an account needs to create it.
struct CatalogueRace
{
    std::uint8_t race = 1;
    Faction faction = Faction::alliance;
    Expansion expansion = Expansion::classic;

    static void fields(auto& self, auto& io)
    {
        io.u8(self.race);
        io.enumeration(self.faction, Faction::horde);
        io.enumeration(self.expansion, Expansion::wotlk);
    }
    friend bool operator==(CatalogueRace const&, CatalogueRace const&) = default;
};

struct CatalogueClass
{
    std::uint8_t class_id = 1;
    Expansion expansion = Expansion::classic; // the expansion an account needs to create it

    static void fields(auto& self, auto& io)
    {
        io.u8(self.class_id);
        io.enumeration(self.expansion, Expansion::wotlk);
    }
    friend bool operator==(CatalogueClass const&, CatalogueClass const&) = default;
};

// One allowed combination of race and class: where it starts, and what it shows on the character screen before its
// first load (the game side applies the whole start kit then, flag `initialise`).
struct CatalogueStart
{
    std::uint8_t race = 1;
    std::uint8_t class_id = 1;
    Position position;
    std::vector<OutfitSlot> outfit;

    static void fields(auto& self, auto& io)
    {
        io.u8(self.race);
        io.u8(self.class_id);
        io.object(self.position);
        io.list(self.outfit, max_outfit_slots);
    }
    friend bool operator==(CatalogueStart const&, CatalogueStart const&) = default;
};

// What the store needs from the game data to create a character, published by every map in StoreHello; the store keeps
// the highest version per expansion, in memory (no map connected: the realm is not in service, and creation answers
// `unavailable`). A race and class combination absent from `starts` cannot be created.
struct CreationCatalogue
{
    Expansion expansion = Expansion::classic; // always given by the map: its realm's version
    std::uint32_t version = 0;
    std::vector<CatalogueRace> races;
    std::vector<CatalogueClass> classes;
    std::vector<CatalogueStart> starts;

    static void fields(auto& self, auto& io)
    {
        io.enumeration(self.expansion, Expansion::wotlk);
        io.u32(self.version);
        io.list(self.races, max_catalogue_races);
        io.list(self.classes, max_catalogue_classes);
        io.list(self.starts, max_catalogue_starts);
    }
    friend bool operator==(CreationCatalogue const&, CreationCatalogue const&) = default;
};

// --- 0x10xx: leases and loads ------------------------------------------------------------------------------------

// A lease the map holds, as it declares it at each (re)connection.
struct HeldLease
{
    std::uint32_t character = limits::min_character;
    std::uint64_t epoch = 0;
    std::uint32_t sent = 0;  // last seq sent
    std::uint32_t acked = 0; // last seq acknowledged

    static void fields(auto& self, auto& io)
    {
        io.u32(self.character, limits::min_character, limits::max_character);
        io.u64(self.epoch);
        io.u32(self.sent);
        io.u32(self.acked);
    }
    friend bool operator==(HeldLease const&, HeldLease const&) = default;
};

enum class LeaseVerdict : std::uint8_t
{
    keep,        // still yours: re-send your outbox
    drop,        // not yours (any more): drop it without saving it
    handed_over, // your handover of it succeeded: to `to`, at `epoch`
};

struct LeaseAnswer
{
    std::uint32_t character = limits::min_character;
    LeaseVerdict verdict = LeaseVerdict::drop;
    std::uint64_t to = 0; // handed_over: the destination process
    std::uint64_t epoch = 0; // handed_over: the new epoch
    std::uint32_t last_applied = 0; // keep: the last write on disk. To acknowledge before anything is dropped: a trade that the store
                                    // took, and whose other character is dropped, is not to be undone

    static void fields(auto& self, auto& io)
    {
        io.u32(self.character, limits::min_character, limits::max_character);
        io.enumeration(self.verdict, LeaseVerdict::handed_over);
        io.u64(self.to);
        io.u64(self.epoch);
        io.u32(self.last_applied);
    }
    friend bool operator==(LeaseAnswer const&, LeaseAnswer const&) = default;
};

struct StoreWelcome
{
    // This run of the store, new at each of its starts: every lease was freed at that start. A map that
    // knew another era drops every character it holds without saving it, empties its outbox and disconnects their
    // players (its leases are all answered `drop`).
    std::uint64_t era = 0;
    std::vector<LeaseAnswer> leases; // one per lease declared, in order
    std::vector<std::uint32_t> freed; // leases granted to this process that it did not declare: freed

    static void fields(auto& self, auto& io)
    {
        io.u64(self.era);
        io.list(self.leases, max_held_leases);
        io.list(self.freed, max_held_leases);
    }
    friend bool operator==(StoreWelcome const&, StoreWelcome const&) = default;
};

// map → the store (resync): the first message after Welcome, at every (re)connection. The reply answers each lease;
// pending commands (ReturnCharacter) are sent right after it and may arrive before it: a map handles a command
// about a lease it declared even while its StoreHello is pending. Then the map re-sends its outbox.
struct StoreHello
{
    static constexpr Opcode opcode{0x1001};
    static constexpr MessageClass message_class = MessageClass::resync;
    using Reply = StoreWelcome;

    std::vector<HeldLease> leases;
    bool has_catalogue = false;
    CreationCatalogue catalogue; // when has_catalogue

    static void fields(auto& self, auto& io)
    {
        io.list(self.leases, max_held_leases);
        io.boolean(self.has_catalogue);
        io.object(self.catalogue);
    }
    friend bool operator==(StoreHello const&, StoreHello const&) = default;
};

enum class LoadResult : std::uint8_t
{
    ok,
    not_found,   // no such character, or deleted
    not_holder,  // this process does not hold it at this epoch
    stale_epoch, // an older epoch
    quarantined, // an administrator must act first
    wrong_realm, // another realm's character
};

enum class ReturnReason : std::uint8_t
{
    login_elsewhere,
    gm,
    account_deleted,
};

// the store → the holding map (command): give the character back. The map removes the player, sends its final write
// with `release`, then acknowledges (CommandAck `done`). A character it never loaded: `not_loaded` (the lease is
// freed); an epoch it no longer holds: `stale`.
struct ReturnCharacter
{
    static constexpr Opcode opcode{0x1003};
    static constexpr MessageClass message_class = MessageClass::command;

    std::uint64_t command_id = 0;
    std::uint32_t character = limits::min_character;
    std::uint64_t epoch = 0;
    ReturnReason reason = ReturnReason::login_elsewhere;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.command_id);
        io.u32(self.character, limits::min_character, limits::max_character);
        io.u64(self.epoch);
        io.enumeration(self.reason, ReturnReason::account_deleted);
    }
    friend bool operator==(ReturnCharacter const&, ReturnCharacter const&) = default;
};

enum class HandoverResult : std::uint8_t
{
    done,        // committed: the destination holds it at `new_epoch`
    stale_epoch, // definitive
    not_holder,  // definitive
    invalid,     // definitive: the character is quarantined
    gap,         // the final difference does not follow the last applied seq: send a full state
    unavailable, // the store cannot write now: the teleport is refused, the character stays
    wrong_realm, // the destination process serves another realm (5-rules S6): refused, the character stays
    unknown_destination, // the destination is not a map process of the peer registry: refused, the character stays
};

struct HandoverDone
{
    HandoverResult result = HandoverResult::unavailable;
    std::uint64_t new_epoch = 0;
    std::uint32_t last_applied = 0; // gap
    std::string detail;             // invalid: what was refused

    static void fields(auto& self, auto& io)
    {
        io.enumeration(self.result, HandoverResult::unknown_destination);
        io.u64(self.new_epoch);
        io.u32(self.last_applied);
        io.string(self.detail, limits::text);
    }
    friend bool operator==(HandoverDone const&, HandoverDone const&) = default;
};

// What the reply says about the final difference's seq (DurableOutbox::request):
// `unavailable`, `wrong_realm` and `unknown_destination` are answered before its numbering, the seq not taken.
[[nodiscard]] inline OutboxVerdict outbox_verdict(HandoverDone const& reply)
{
    switch (reply.result)
    {
    case HandoverResult::done: return OutboxVerdict::took();
    case HandoverResult::gap: return OutboxVerdict::gap(0, reply.last_applied);
    case HandoverResult::stale_epoch: return OutboxVerdict::dropped(0, WriteRefusal::stale_epoch, reply.detail);
    case HandoverResult::not_holder: return OutboxVerdict::dropped(0, WriteRefusal::not_holder, reply.detail);
    case HandoverResult::invalid: return OutboxVerdict::dropped(0, WriteRefusal::invalid, reply.detail);
    case HandoverResult::unavailable:
    case HandoverResult::wrong_realm:
    case HandoverResult::unknown_destination: return OutboxVerdict::refused();
    }
    return OutboxVerdict::refused();
}

enum class QuarantineResult : std::uint8_t
{
    quarantined, // done (or already)
    not_holder,  // only the holder at this epoch may report it
    not_found,
};

// --- 0x11xx: numbered character writes -------------------------------------------------------------------------

// Units of one item entry an action consumes (the enchantment cast in a trade's "will not be traded" slot uses the
// enchanter's reagents): a sink the conservation check counts.
struct ItemUnits
{
    std::uint32_t entry = 0;
    std::uint32_t count = 1;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.entry);
        io.u32(self.count, 1, 0xFFFFFFFF);
    }
    friend bool operator==(ItemUnits const&, ItemUnits const&) = default;
};

// --- 0x12xx: durable identifiers -------------------------------------------------------------------------------

enum class ReserveKind : std::uint8_t
{
    item,
    pet,
    corpse,
};

enum class IdResult : std::uint8_t
{
    ok,
    exhausted,   // the kind is used up: refused, never wrapped
    not_allowed, // count out of bounds
    unavailable, // the store cannot write now: retry
};

struct IdRange
{
    IdResult result = IdResult::unavailable;
    std::uint64_t first = 0;
    std::uint64_t last = 0; // inclusive

    static void fields(auto& self, auto& io)
    {
        io.enumeration(self.result, IdResult::unavailable);
        io.u64(self.first);
        io.u64(self.last);
    }
    friend bool operator==(IdRange const&, IdRange const&) = default;
};

// map → the store (keyed durable write): a range of durable ids for this process, on disk before the reply. The map
// draws from it at an object's first save; a range lost with the process is skipped for ever.
struct IdReserve
{
    static constexpr Opcode opcode{0x1201};
    static constexpr MessageClass message_class = MessageClass::durable_keyed;
    using Reply = IdRange;

    std::uint64_t key = 0; // idempotency key: non-zero, unique per sender
    ReserveKind kind = ReserveKind::item;
    std::uint32_t count = 1;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.key, limits::min_key, limits::max_key);
        io.enumeration(self.kind, ReserveKind::corpse);
        io.u32(self.count, 1, max_id_reserve);
    }
    friend bool operator==(IdReserve const&, IdReserve const&) = default;
};

// --- Loads, handovers, writes: the character in rows ----------------------

struct CharacterImageReply
{
    LoadResult result = LoadResult::not_found;
    CharacterImage image; // when ok

    static void fields(auto& self, auto& io)
    {
        io.enumeration(self.result, LoadResult::wrong_realm);
        io.object(self.image);
    }
    friend bool operator==(CharacterImageReply const&, CharacterImageReply const&) = default;
};

// map → the store (read): the whole character, once its lease is granted to this process. A character marked to
// convert (image.convert) comes with the rows of its former version: the map converts them and writes a full state marked `converted`, or refuses it
// (CharacterRefused).
struct LoadCharacter
{
    static constexpr Opcode opcode{0x1007};
    static constexpr MessageClass message_class = MessageClass::read;
    static constexpr Priority message_priority = Priority::p3;
    using Reply = CharacterImageReply;

    std::uint32_t character = limits::min_character;
    std::uint64_t epoch = 0; // from the session's handover

    static void fields(auto& self, auto& io)
    {
        io.u32(self.character, limits::min_character, limits::max_character);
        io.u64(self.epoch);
    }
    friend bool operator==(LoadCharacter const&, LoadCharacter const&) = default;
};

// map → the store (numbered durable write; its reply replaces the DurableAck): the final write and the move of the
// lease to the destination process, in one transaction. Replayable: a replay gets the same reply.
struct Handover
{
    static constexpr Opcode opcode{0x1008};
    static constexpr MessageClass message_class = MessageClass::durable_numbered;
    using Reply = HandoverDone;

    std::uint32_t character = limits::min_character;
    std::uint64_t epoch = 0;
    std::uint32_t seq = 0;
    std::uint64_t to = 0; // the destination process
    Difference difference;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.character, limits::min_character, limits::max_character);
        io.u64(self.epoch);
        io.u32(self.seq);
        io.u64(self.to);
        io.object(self.difference);
    }
    friend bool operator==(Handover const&, Handover const&) = default;
};

enum class RefusalReason : std::uint8_t
{
    conversion,   // the map cannot convert the rows of the former version
    content,      // the rows name game content the map does not have (a spell, an item template...)
    inconsistent, // the rows break a rule of the game the map cannot repair
};

struct CharacterRefusedResult
{
    QuarantineResult result = QuarantineResult::not_found;

    static void fields(auto& self, auto& io) { io.enumeration(self.result, QuarantineResult::not_found); }
    friend bool operator==(CharacterRefusedResult const&, CharacterRefusedResult const&) = default;
};

// map → the store (keyed durable write): the holder cannot take a loaded character (rows always decode: what may fail
// is the game side's reading of them). The character is quarantined (no lease until an administrator acts) with the
// reason written, an alarm raised; the map drops it without saving it.
struct CharacterRefused
{
    static constexpr Opcode opcode{0x1009};
    static constexpr MessageClass message_class = MessageClass::durable_keyed;
    using Reply = CharacterRefusedResult;

    std::uint64_t key = 0; // idempotency key: non-zero, unique per sender
    std::uint32_t character = limits::min_character;
    std::uint64_t epoch = 0;
    RefusalReason reason = RefusalReason::conversion;
    std::uint8_t domain = 0; // the domain at fault (msg/gen/CharacterRows.h), 0: none in particular
    std::string detail;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.key, limits::min_key, limits::max_key);
        io.u32(self.character, limits::min_character, limits::max_character);
        io.u64(self.epoch);
        io.enumeration(self.reason, RefusalReason::inconsistent);
        io.u8(self.domain);
        io.string(self.detail, limits::text);
    }
    friend bool operator==(CharacterRefused const&, CharacterRefused const&) = default;
};

// map → the store (numbered durable write): what changed in a character since its previous write (a difference),
// or the whole character (a full state). Acknowledged by DurableAck after the commit (cumulative, per commit and per
// map), or refused by WriteRefused.
struct CharacterWrite
{
    static constexpr Opcode opcode{0x1103};
    static constexpr MessageClass message_class = MessageClass::durable_numbered;

    std::uint32_t character = limits::min_character;
    std::uint64_t epoch = 0;
    std::uint32_t seq = 0;
    Difference difference; // its flags: full_state, logout, release, converted

    static void fields(auto& self, auto& io)
    {
        io.u32(self.character, limits::min_character, limits::max_character);
        io.u64(self.epoch);
        io.u32(self.seq);
        io.object(self.difference);
    }
    friend bool operator==(CharacterWrite const&, CharacterWrite const&) = default;
};

// One character's part of a CharacterWrites.
struct WriteEntry
{
    std::uint32_t character = limits::min_character;
    std::uint64_t epoch = 0;
    std::uint32_t seq = 0;
    Difference difference;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.character, limits::min_character, limits::max_character);
        io.u64(self.epoch);
        io.u32(self.seq);
        io.object(self.difference);
    }
    friend bool operator==(WriteEntry const&, WriteEntry const&) = default;
};

// map → the store (numbered durable write): writes of several characters **held by this map**, in one
// transaction, all or nothing (a trade). The only write in which an item may change holder: from one of its
// characters to another, put in the difference of the character it goes to, never `destroyed` by the one it leaves.
// Acknowledged by one DurableAck entry per character; refused as a whole. It carries the
// move's own effects only (each character's pending difference left before it), so the store checks conservation
// over its characters: the money they hold together, and the units of each item entry they hold together, are
// unchanged, but for the units `consumed` declares. Anything else is `invalid`.
struct CharacterWrites
{
    static constexpr Opcode opcode{0x1104};
    static constexpr MessageClass message_class = MessageClass::durable_numbered;

    std::vector<WriteEntry> writes; // 1 to 16 characters, each once (a trade has 2)
    std::vector<ItemUnits> consumed;   // sinks of item units declared by the move itself

    static void fields(auto& self, auto& io)
    {
        io.list(self.writes, max_writes_together);
        io.list(self.consumed, max_consumed);
    }
    friend bool operator==(CharacterWrites const&, CharacterWrites const&) = default;
};

// The families, for Registry.h.
using StoreLeaseFamily = TypeList<CatalogueRace, CatalogueClass, CatalogueStart, CreationCatalogue, HeldLease,
                                  LeaseAnswer, StoreWelcome, StoreHello, ReturnCharacter, HandoverDone,
                                  CharacterImageReply, LoadCharacter, Handover, CharacterRefusedResult,
                                  CharacterRefused>;
using StoreWriteFamily = TypeList<CharacterWrite, WriteEntry, ItemUnits, CharacterWrites>;
using StoreIdFamily = TypeList<IdRange, IdReserve>;

} // namespace msg

} // namespace cm::link
