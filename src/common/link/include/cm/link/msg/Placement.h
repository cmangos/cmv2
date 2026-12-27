// SPDX-License-Identifier: MIT
// Family 0x0Bxx, placement (L10 and L11): which process of a realm hosts which
// map, the leases of a realm's unique maps, the directory pushed to the realm's relays and maps, and the centre's
// orders to move a player.
//
//   map → the login service        MapHello → MapWelcome (resync: what it can host, the unique maps it holds; the reply: keep or
//                         lost for each, its assignment, the realm's time), MapLeaseAcquire → MapLease,
//                         MapLeaseRelease → MapReleased (keyed durable writes, on disk before the reply)
//   relay, map → the login service ProcessLoad (state: players and capacity)
//   the login service → relay, map ProcessDirectory (state: whole, at each change and after each hello)
//   the login service → map        TransferPlayer (command, to the process holding the character)
//
// A unique map (a realm's continents, and the maps its administration declares unique) has at most one host: a map
// epoch per (realm, map), + 1 at each grant, durable, never reused. A holder's lease lives with its link to the login service;
// after T_lease (60 s) without contact it becomes releasable, and at the holder's confirmed death it is free at
// once. The assignment is static (placement v0): declared by the realm's administration, by host.
//
// RealmSettings (0x0B08) is in msg/Realm.h.
#pragma once

#include <cm/link/Limits.h>
#include <cm/link/Message.h>
#include <cm/link/Messages.h>
#include <cm/link/msg/StoreData.h>   // Position, min_realm, max_realm
#include <cm/link/msg/Supervision.h> // Capabilities, ProcessKind, map_types

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace cm::link
{

namespace msg
{

inline constexpr std::size_t max_directory_processes = 1024; // the processes of one realm

// --- MapHello → MapWelcome (resync) --------------------------------------------------------------------------------

// A unique map's lease, as its holder declares it (MapHello) or the directory shows it.
struct MapEpoch
{
    std::uint32_t map = 0;
    std::uint64_t epoch = 1; // a granted lease's epoch: never 0

    static void fields(auto& self, auto& io)
    {
        io.u32(self.map);
        io.u64(self.epoch, limits::min_key, limits::max_key);
    }
    friend bool operator==(MapEpoch const&, MapEpoch const&) = default;
};

enum class MapVerdict : std::uint8_t
{
    keep, // still this process's, with the epoch it declared: it goes on
    lost, // another process took it (or a newer epoch was granted): the process drops the map now
};

struct MapKept
{
    std::uint32_t map = 0;
    MapVerdict verdict = MapVerdict::lost;
    std::uint64_t epoch = 0; // the map's current epoch

    static void fields(auto& self, auto& io)
    {
        io.u32(self.map);
        io.enumeration(self.verdict, MapVerdict::lost);
        io.u64(self.epoch);
    }
    friend bool operator==(MapKept const&, MapKept const&) = default;
};

struct MapWelcome
{
    std::uint8_t realm = 1;
    std::uint64_t realm_time_us = 0;      // the realm's time: the centre's clock, Unix µs
    std::vector<std::uint32_t> assignment; // the unique maps this process is to host (MapLeaseAcquire them)
    std::uint8_t instance_types = 0;       // map_types bits: the instanced maps it may receive (Route, later)
    std::vector<MapKept> maps;             // a verdict for each unique map it declared

    static void fields(auto& self, auto& io)
    {
        io.u8(self.realm, min_realm, max_realm);
        io.u64(self.realm_time_us);
        io.list(self.assignment, limits::maps);
        io.u8(self.instance_types);
        io.list(self.maps, limits::maps);
    }
    friend bool operator==(MapWelcome const&, MapWelcome const&) = default;
};

// map → the login service (resync): the first message after Welcome, at each connection. Then the login service pushes the realm's
// RealmSettings and ProcessDirectory.
struct MapHello
{
    static constexpr Opcode opcode{0x0B01};
    static constexpr MessageClass message_class = MessageClass::resync;
    using Reply = MapWelcome;

    Capabilities capabilities;     // what it can host
    std::string relay_host;        // where relays reach it (empty: the address the login service sees)
    std::uint16_t relay_port = 0;  // 0: not known yet
    std::vector<MapEpoch> held;    // the unique maps it holds, with their epochs
    std::uint32_t players = 0;     // its load (as ProcessLoad)
    std::uint32_t capacity = 0;    // 0: unknown

    static void fields(auto& self, auto& io)
    {
        io.object(self.capabilities);
        io.string(self.relay_host, limits::host);
        io.u16(self.relay_port);
        io.list(self.held, limits::maps);
        io.u32(self.players);
        io.u32(self.capacity);
    }
    friend bool operator==(MapHello const&, MapHello const&) = default;
};

// --- MapLeaseAcquire → MapLease, MapLeaseRelease → MapReleased (keyed durable writes: the process and the map) -----

enum class MapLeaseResult : std::uint8_t
{
    granted,      // on disk: `epoch` is this process's (asked again while it holds it: the same epoch)
    held,         // another live process holds it (`holder`): ask again later
    not_assigned, // not one of this process's unique maps, or not a unique map of its realm
    unavailable,  // the login service cannot write now (degraded): ask again later
};

struct MapLeaseEntry
{
    std::uint32_t map = 0;
    MapLeaseResult result = MapLeaseResult::unavailable;
    std::uint64_t epoch = 0;  // with granted
    std::uint64_t holder = 0; // with held: the process holding it

    static void fields(auto& self, auto& io)
    {
        io.u32(self.map);
        io.enumeration(self.result, MapLeaseResult::unavailable);
        io.u64(self.epoch);
        io.u64(self.holder);
    }
    friend bool operator==(MapLeaseEntry const&, MapLeaseEntry const&) = default;
};

struct MapLease
{
    std::vector<MapLeaseEntry> maps; // one per map asked, in the order asked

    static void fields(auto& self, auto& io) { io.list(self.maps, limits::maps); }
    friend bool operator==(MapLease const&, MapLease const&) = default;
};

// map → the login service: take the leases of unique maps. A map is granted (epoch + 1, on disk before the reply) when it is
// assigned to this process and free, or held by a process that is dead, or silent for T_lease.
struct MapLeaseAcquire
{
    static constexpr Opcode opcode{0x0B02};
    static constexpr MessageClass message_class = MessageClass::durable_keyed;
    using Reply = MapLease;

    std::vector<std::uint32_t> maps;

    static void fields(auto& self, auto& io) { io.list(self.maps, limits::maps); }
    friend bool operator==(MapLeaseAcquire const&, MapLeaseAcquire const&) = default;
};

enum class MapReleaseResult : std::uint8_t
{
    released,   // free on disk (also: it was free already with this epoch)
    not_holder, // another process holds it, or a newer epoch was granted: nothing done
};

struct MapReleased
{
    MapReleaseResult result = MapReleaseResult::not_holder;
    std::uint64_t epoch = 0; // the map's current epoch

    static void fields(auto& self, auto& io)
    {
        io.enumeration(self.result, MapReleaseResult::not_holder);
        io.u64(self.epoch);
    }
    friend bool operator==(MapReleased const&, MapReleased const&) = default;
};

// map → the login service: give a unique map back (the process stops hosting it).
struct MapLeaseRelease
{
    static constexpr Opcode opcode{0x0B03};
    static constexpr MessageClass message_class = MessageClass::durable_keyed;
    using Reply = MapReleased;

    std::uint32_t map = 0;
    std::uint64_t epoch = 1;

    static void fields(auto& self, auto& io)
    {
        io.u32(self.map);
        io.u64(self.epoch, limits::min_key, limits::max_key);
    }
    friend bool operator==(MapLeaseRelease const&, MapLeaseRelease const&) = default;
};

// --- ProcessDirectory (state, the login service → relays and maps) -----------------------------------------------------------

struct DirectoryProcess
{
    std::uint64_t process = 0;
    ProcessKind kind = ProcessKind::map; // map or relay
    bool ready = false;                  // linked to the login service and said its hello
    std::string host;                    // a map's address for relays (empty: none yet)
    std::uint16_t port = 0;
    std::vector<MapEpoch> maps;          // the unique maps it holds, with their epochs

    static void fields(auto& self, auto& io)
    {
        io.u64(self.process);
        io.enumeration(self.kind, ProcessKind::map);
        io.boolean(self.ready);
        io.string(self.host, limits::host);
        io.u16(self.port);
        io.list(self.maps, limits::maps);
    }
    friend bool operator==(DirectoryProcess const&, DirectoryProcess const&) = default;
};

// the login service → the realm's relays and maps (state): every live process of the realm, whole, at each change and after
// each RelayHello or MapHello. The highest version wins (it only grows, across restarts of the login service too).
struct ProcessDirectory
{
    static constexpr Opcode opcode{0x0B07};
    static constexpr MessageClass message_class = MessageClass::state;

    std::uint8_t realm = 1;
    std::uint64_t version = 0;
    std::vector<DirectoryProcess> processes;

    static void fields(auto& self, auto& io)
    {
        io.u8(self.realm, min_realm, max_realm);
        io.u64(self.version);
        io.list(self.processes, max_directory_processes);
    }
    friend bool operator==(ProcessDirectory const&, ProcessDirectory const&) = default;
};

// --- TransferPlayer (command, the login service → the map holding the character) -------------------------------------------

enum class TransferReason : std::uint8_t
{
    battleground,
    gm,
};

// the login service → the holding map: move a player to another process (a decision of the centre: a battleground, a game
// master). Aimed at (character, epoch): a map that no longer holds that epoch acks `stale`, and the login service asks the store
// for the current holder (HolderOf) and sends it again once. The map starts the handover (Handover with the store) to
// `process`. The battle status record comes with the battlegrounds.
struct TransferPlayer
{
    static constexpr Opcode opcode{0x0B09};
    static constexpr MessageClass message_class = MessageClass::command;

    std::uint64_t command_id = 0;
    std::uint32_t character = limits::min_character;
    std::uint64_t epoch = 1;   // the holder's lease
    std::uint64_t process = 0; // the destination process
    Position destination;      // map, instance (0: the map's unique copy), position
    TransferReason reason = TransferReason::gm;

    static void fields(auto& self, auto& io)
    {
        io.u64(self.command_id);
        io.u32(self.character, limits::min_character, limits::max_character);
        io.u64(self.epoch, limits::min_key, limits::max_key);
        io.u64(self.process);
        io.object(self.destination);
        io.enumeration(self.reason, TransferReason::gm);
    }
    friend bool operator==(TransferPlayer const&, TransferPlayer const&) = default;
};

// --- ProcessLoad (state, relay or map → the login service) -----------------------------------------------------------------

// The process's load, for the realm list's population and placement; at its hello and at each change worth telling.
struct ProcessLoad
{
    static constexpr Opcode opcode{0x0B0A};
    static constexpr MessageClass message_class = MessageClass::state;

    std::uint32_t players = 0;
    std::uint32_t capacity = 0; // 0: unknown

    static void fields(auto& self, auto& io)
    {
        io.u32(self.players);
        io.u32(self.capacity);
    }
    friend bool operator==(ProcessLoad const&, ProcessLoad const&) = default;
};

using PlacementFamily = TypeList<MapEpoch, MapKept, MapWelcome, MapHello, MapLeaseEntry, MapLease, MapLeaseAcquire,
                                 MapReleased, MapLeaseRelease, DirectoryProcess, ProcessDirectory, TransferPlayer,
                                 ProcessLoad>;

} // namespace msg

[[nodiscard]] constexpr std::string_view to_string(msg::MapLeaseResult result) noexcept
{
    switch (result)
    {
    case msg::MapLeaseResult::granted: return "granted";
    case msg::MapLeaseResult::held: return "held";
    case msg::MapLeaseResult::not_assigned: return "not_assigned";
    case msg::MapLeaseResult::unavailable: return "unavailable";
    }
    return "unknown";
}

[[nodiscard]] constexpr std::string_view to_string(msg::MapReleaseResult result) noexcept
{
    return result == msg::MapReleaseResult::released ? "released" : "not_holder";
}

[[nodiscard]] constexpr std::string_view to_string(msg::MapVerdict verdict) noexcept
{
    return verdict == msg::MapVerdict::keep ? "keep" : "lost";
}

} // namespace cm::link
