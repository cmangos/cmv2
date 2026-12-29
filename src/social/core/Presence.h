// SPDX-License-Identifier: MIT
// Who is in the world of a realm, where their client is, what the game says of them. It comes from the maps: who enters, who leaves,
// what changes, and all of them again at every connection (SocialHello).
//
//   older news   every time a character is given to a map, its epoch grows: what is said of an older one is ignored. One that left
//                keeps a tombstone for a while, so that late news do not bring it back
//   a move       from one map to another: it is in transit, not offline, unless no map takes it within 10 s. One that a map no
//                longer lists when it connects again likewise
//   a link lost  the map may live: its players stay. When it is dead, the relay says that they are out
//
// Found by number, by name, by zone, by map. One thread.
#pragma once

#include "social/core/Types.h"

#include <cm/link/msg/SocialMap.h>

#include <chrono>
#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace cm::social
{

struct Player
{
    Guid guid = 0;
    AccountId account = 0;
    ProcessId map = 0; // the map process that announced it last
    link::msg::Route route;
    Epoch epoch = 0;
    link::msg::GameFacts facts;
    std::string key; // name_key(facts.name)
    bool in_transit = false;
    Clock::time_point transit_until{};
};

enum class PresenceResult : std::uint8_t
{
    applied,
    stale,   // older than the epoch known (or a tombstone's): ignored
    unknown, // about a character not present (facts, or a leave): ignored
};

struct PresenceCounters
{
    std::uint64_t entered = 0;  // PlayerEntered applied (the entries of SocialHello included)
    std::uint64_t left = 0;     // PlayerLeft applied
    std::uint64_t facts = 0;    // PlayerFacts applied
    std::uint64_t stale = 0;    // messages of an older epoch, ignored
    std::uint64_t unknown = 0;  // messages about a character not present, ignored
    std::uint64_t transits = 0; // moves into transit (transfer_out, or missing from a map's resync)
    std::uint64_t transit_expired = 0; // in transit too long: offline
    std::uint64_t offline = 0;  // characters taken offline
    std::uint64_t resyncs = 0;  // SocialHello taken
};

class Presence
{
public:
    // What a change did: the characters that entered (or changed route: what waits for them is tried again), and those taken
    // offline. `logins`: those of `entered` that came by a login, never by a move nor after a restart: their friends are told.
    // `quit`: those of `offline` of whom it is known that they left the game; the others were cut, or nobody can say.
    struct Changes
    {
        std::vector<Guid> entered;
        std::vector<Guid> offline;
        std::vector<Guid> logins;
        std::vector<Guid> quit;
    };

    explicit Presence(std::chrono::milliseconds transit = std::chrono::seconds{10},
                      std::chrono::milliseconds tombstone = std::chrono::minutes{10});

    PresenceResult enter(ProcessId map, link::msg::PlayerPresence const& player, Clock::time_point now,
                         Changes& changes, bool login = false);
    PresenceResult leave(ProcessId map, Guid guid, Epoch epoch, link::msg::LeaveReason reason,
                         Clock::time_point now, Changes& changes);
    PresenceResult facts(ProcessId map, Guid guid, Epoch epoch, link::msg::GameFacts const& facts);
    // A map's full list (SocialHello): its players entered; those it held before and no longer lists, in transit.
    // The number taken.
    std::size_t resync(ProcessId map, std::span<const link::msg::PlayerPresence> players, Clock::time_point now,
                       Changes& changes);
    // Transits past their time go offline; old tombstones are dropped.
    void tick(Clock::time_point now, Changes& changes);

    [[nodiscard]] Player const* find(Guid guid) const;
    // By name, whatever its case.
    [[nodiscard]] Player const* find_name(std::string_view name) const;
    [[nodiscard]] std::vector<Guid> in_zone(std::uint32_t zone) const;
    // Every character present, in transit included.
    [[nodiscard]] std::vector<Guid> guids() const;

    [[nodiscard]] std::size_t size() const noexcept { return m_players.size(); }
    [[nodiscard]] std::size_t in_transit() const noexcept { return m_transit.size(); }
    [[nodiscard]] std::size_t tombstones() const noexcept { return m_tombstones.size(); }
    [[nodiscard]] PresenceCounters const& counters() const noexcept { return m_counters; }

private:
    struct Tombstone
    {
        Epoch epoch = 0;
        Clock::time_point until{};
    };

    void index(Player& player, link::msg::GameFacts const& old_facts, bool is_new);
    void start_transit(Player& player, Clock::time_point now);
    void end_transit(Player& player);
    void remove(Guid guid, Clock::time_point now, Changes& changes);
    void unname(std::string const& key, Guid guid);

    std::chrono::milliseconds m_transit_time;
    std::chrono::milliseconds m_tombstone_time;
    std::unordered_map<Guid, Player> m_players;
    std::unordered_map<std::string, std::vector<Guid>> m_names; // one per name, unless two share it (never, normally)
    std::unordered_map<std::uint32_t, std::unordered_set<Guid>> m_zones;
    std::unordered_map<ProcessId, std::unordered_set<Guid>> m_maps;
    std::map<Guid, Clock::time_point> m_transit;
    std::unordered_map<Guid, Tombstone> m_tombstones;
    Clock::time_point m_last_purge{};
    PresenceCounters m_counters;
};

} // namespace cm::social
